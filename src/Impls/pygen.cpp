#include "headers/pygen.h"

#include <set>

using namespace std;

/*  Python 关键字, 以及生成代码里用到的模块名和 nn.Module 已有的属性.
    与它们重名的标识符后面加下划线. */
// clang-format off
const set<string> python_names = {
    "False", "None", "True", "and", "as", "assert", "async", "await", "class", "def",
    "del", "elif", "except", "finally", "for", "from", "global", "import", "in", "is",
    "lambda", "nonlocal", "not", "or", "pass", "raise", "try", "with", "yield", "int",
    "float", "self", "super", "torch", "math", "rt", "F", "add_module", "apply",
    "buffers", "children", "compile", "cpu", "cuda", "double", "eval", "forward", "half",
    "modules", "parameters", "state_dict", "to", "train", "training", "type", "zero_grad",
    "share_memory",
};
// clang-format on

string mangle_name(const string& name) {
    return python_names.count(name) != 0 ? name + "_" : name;
}

class PythonWriter {
  public:
    PythonWriter(const Module* m, bool dynamic, ostream& out)
        : module_(m), dynamic_(dynamic), out_(out) {}

    void write_module();

  private:
    const Module* module_;
    bool dynamic_;
    ostream& out_;
    vector<string> lines_;  // 已生成的行, 便于删掉多余的 pass 与 continue
    const Function* func_ = nullptr;
    int depth_ = 0;
    set<string> globals_;

    void write_line(const string& text);
    void write_gap(int count);
    bool drop_line(const string& text);
    void write_layer(const LayerInfo* layer);
    void write_function(const Function* f, const string& name);
    void write_entry();

    void write_block(const BasicBlock* bb, const BasicBlock* pending, const BasicBlock* loop);
    void write_loop(const BasicBlock* header, const BasicBlock* pending, const BasicBlock* outer);
    void write_jump(const BasicBlock* from, const BasicBlock* to, const BasicBlock* pending,
                    const BasicBlock* loop);
    void write_fork(const BasicBlock* bb, const BasicBlock* pending, const BasicBlock* loop);
    void write_copies(const BasicBlock* from, const BasicBlock* to);
    void write_inst(const Value* x);

    string value_name(const Value* v);
    string dim_name(const string& name);
    string dim_text(const Poly& p);
    string operand(const Value* v);
    string detached(const Value* v);
    string condition(const Value* v);
    string expression(const Value* x);
    string template_text(const Value* x);
    string call_text(const Value* x);
};

bool holds_tensor(const Value* v) {
    return v->type == IRType::TENSOR || v->type == IRType::INDEX;
}

/* 用逗号连接. */
string join_text(const vector<string>& parts) {
    string text;
    for (const string& part : parts) {
        text += text.empty() ? part : ", " + part;
    }
    return text;
}

void PythonWriter::write_line(const string& text) {
    lines_.push_back(string(depth_ * 4, ' ') + text);
}

void PythonWriter::write_gap(int count) {
    for (int i = 0; i < count; ++i) {
        lines_.push_back("");
    }
}

/* 最后一行正好是当前缩进下的 text 时删掉它. */
bool PythonWriter::drop_line(const string& text) {
    if (lines_.empty() || lines_.back() != string(depth_ * 4, ' ') + text) {
        return false;
    }
    lines_.pop_back();
    return true;
}

// ---------------------------------------------------------------- 名字与表达式

/* 局部变量名. 不能与模块级名字重复, 否则 Python 会把后者当成未赋值的局部变量. */
string PythonWriter::value_name(const Value* v) {
    string name = mangle_name(v->name);
    while (globals_.count(name) != 0) {
        name += "_";
    }
    return name;
}

/* 维度变量在函数体里的写法: 层的维度是属性, 其余是局部变量. */
string PythonWriter::dim_name(const string& name) {
    if (func_ != nullptr && func_->layer != nullptr) {
        for (const string& dim : func_->layer->dims) {
            if (dim == name) {
                return "self." + mangle_name(name);
            }
        }
    }
    return mangle_name(name);
}

string PythonWriter::dim_text(const Poly& p) {
    set<string> names;
    collect_symbols(p, names);
    map<string, Poly> renamed;
    for (const string& name : names) {
        renamed[name] = make_symbol(dim_name(name));
    }
    return format_poly(substitute(p, renamed));
}

/*  标量中间结果只用一次且在同一块里用掉时, 直接写进使用它的表达式.
    标量运算没有副作用, 块内的变量也不会被重新赋值, 所以推迟求值不改变结果. */
bool is_inlined(const Value* v) {
    if (v->kind != ValueKind::INST || holds_tensor(v) || v->users.size() != 1) {
        return false;
    }
    const Value* user = v->users[0];
    if (user->op == Opcode::PHI) {
        // phi 的读取发生在来源块的末尾.
        for (size_t i = 0; i < user->ops.size(); ++i) {
            if (user->ops[i] == v && user->blocks[i] != v->parent) {
                return false;
            }
        }
    } else if (user->parent != v->parent) {
        return false;
    }

    switch (v->op) {
        case Opcode::ADD:
        case Opcode::SUB:
        case Opcode::MUL:
        case Opcode::DIV:
        case Opcode::MOD:
        case Opcode::CMP:
        case Opcode::NOT:
        case Opcode::TOFLOAT: return true;
        case Opcode::BUILTIN:
            return v->builtin->id == BuiltinId::SIZE || v->builtin->id == BuiltinId::SCALAR;
        default: return false;
    }
}

string PythonWriter::operand(const Value* v) {
    switch (v->kind) {
        case ValueKind::CONST: {
            const string text = v->type == IRType::INT ? to_string(v->number) : v->text;
            return text[0] == '-' ? "(" + text + ")" : text;
        }
        case ValueKind::UNKNOWN:
        case ValueKind::UNDEF: return "None";
        case ValueKind::ARG: return value_name(v);
        case ValueKind::INST: break;
    }
    if (v->op == Opcode::WEIGHT) {
        return "self." + mangle_name(v->text);
    }
    if (v->op == Opcode::DIM) {
        return dim_name(v->text);
    }
    if (is_inlined(v)) {
        return expression(v);
    }
    return value_name(v);
}

/*  值要离开当前表达式继续存活时的写法.
    权重对象在更新后会指向新数据, 取一个视图才能保留更新前的值, 符合 ToyTensor 的值语义. */
string PythonWriter::detached(const Value* v) {
    const string text = operand(v);
    if (v->kind == ValueKind::INST && v->op == Opcode::WEIGHT) {
        return text + ".view_as(" + text + ")";
    }
    return text;
}

string PythonWriter::condition(const Value* v) {
    static const char* symbols[] = {" == ", " != ", " < ", " > ", " <= ", " >= "};
    if (v->kind == ValueKind::INST && v->op == Opcode::CMP && is_inlined(v)) {
        return operand(v->ops[0]) + symbols[(int)v->pred] + operand(v->ops[1]);
    }
    if (v->kind == ValueKind::INST && v->op == Opcode::NOT && is_inlined(v)) {
        return "not (" + condition(v->ops[0]) + ")";
    }
    return operand(v);
}

/* 展开内建函数的 python 模板, 占位符见 builtins.h. */
string PythonWriter::template_text(const Value* x) {
    const string& pattern = x->builtin->python;
    string text;
    for (size_t i = 0; i < pattern.size(); ++i) {
        if (pattern[i] != '{') {
            text += pattern[i];
            continue;
        }

        const size_t close = pattern.find('}', i);
        string slot = pattern.substr(i + 1, close - i - 1);
        if (slot[0] == '*') {
            vector<string> parts;
            for (size_t k = stoul(slot.substr(1)); k < x->ops.size(); ++k) {
                parts.push_back(operand(x->ops[k]));
            }
            text += join_text(parts);
        } else {
            text += operand(x->ops[stoul(slot)]);
        }
        i = close;
    }
    return text;
}

string PythonWriter::call_text(const Value* x) {
    vector<string> args;
    for (const Value* op : x->ops) {
        args.push_back(detached(op));
    }
    string callee = mangle_name(x->callee->name);
    if (x->instance != nullptr) {
        const bool own = func_->layer != nullptr;
        callee = (own ? "self." : "") + mangle_name(x->instance->name);
    }
    return callee + "(" + join_text(args) + ")";
}

/* 一条有结果的指令的右值. 二元运算自带括号, 可以直接嵌进别的表达式. */
string PythonWriter::expression(const Value* x) {
    static const map<Opcode, string> symbols = {
        {Opcode::ADD, " + "}, {Opcode::SUB, " - "},    {Opcode::MUL, " * "},
        {Opcode::MOD, " % "}, {Opcode::MATMUL, " @ "},
    };

    switch (x->op) {
        case Opcode::ADD:
        case Opcode::SUB:
        case Opcode::MUL:
        case Opcode::MOD:
        case Opcode::MATMUL:
            return "(" + operand(x->ops[0]) + symbols.at(x->op) + operand(x->ops[1]) + ")";
        case Opcode::DIV: {
            const string symbol = x->type == IRType::INT ? " // " : " / ";
            return "(" + operand(x->ops[0]) + symbol + operand(x->ops[1]) + ")";
        }
        case Opcode::CMP: {
            static const char* relations[] = {" == ", " != ", " < ", " > ", " <= ", " >= "};
            return "int(" + operand(x->ops[0]) + relations[(int)x->pred] + operand(x->ops[1]) +
                   ")";
        }
        case Opcode::NOT: return "int(not " + operand(x->ops[0]) + ")";
        case Opcode::TOFLOAT: return "float(" + operand(x->ops[0]) + ")";
        case Opcode::BUILTIN: return template_text(x);
        case Opcode::CALL: return call_text(x);
        case Opcode::ASSERT: {
            vector<string> dims;
            for (size_t i = 1; i < x->ops.size(); ++i) {
                dims.push_back(operand(x->ops[i]));
            }
            const string where = to_string(x->loc.line) + ":" + to_string(x->loc.column);
            return "rt.check(" + detached(x->ops[0]) + ", [" + join_text(dims) + "], \"" + where +
                   " " + x->purpose + "\")";
        }
        default: return "None";
    }
}

/* 去掉表达式最外层成对的括号, 让单独一行的赋值更好读. */
string strip_parens(const string& text) {
    if (text.empty() || text.front() != '(' || text.back() != ')') {
        return text;
    }
    int depth = 0;
    for (size_t i = 0; i + 1 < text.size(); ++i) {
        depth += text[i] == '(';
        depth -= text[i] == ')';
        if (depth == 0) {
            return text;
        }
    }
    return text.substr(1, text.size() - 2);
}

// ---------------------------------------------------------------- 控制流还原

void PythonWriter::write_inst(const Value* x) {
    const bool silent = x->op == Opcode::PHI || x->op == Opcode::WEIGHT || x->op == Opcode::DIM;
    if (silent || is_terminator(x) || is_inlined(x)) {
        return;
    }

    string line = strip_parens(expression(x));
    if (has_result(x) && !x->users.empty()) {
        line = value_name(x) + " = " + line;
    }
    if (holds_tensor(x) && x->shape.known) {
        line += "  # " + format_shape(x->shape);
    }
    write_line(line);
}

/*  消去 phi: 在 from 到 to 的边上给 to 的 phi 变量赋值.
    多个 phi 必须同时更新, 例如交换两个变量, 用 Python 的元组赋值实现. */
void PythonWriter::write_copies(const BasicBlock* from, const BasicBlock* to) {
    vector<string> targets;
    vector<string> sources;
    for (const Value* phi : to->insts) {
        if (phi->op != Opcode::PHI) {
            break;
        }
        for (size_t i = 0; i < phi->ops.size(); ++i) {
            const Value* source = phi->ops[i];
            if (phi->blocks[i] == from && source != phi && source->kind != ValueKind::UNDEF) {
                targets.push_back(value_name(phi));
                sources.push_back(targets.size() > 1 || source->op != Opcode::ADD
                                      ? detached(source)
                                      : strip_parens(detached(source)));
            }
        }
    }
    if (!targets.empty()) {
        write_line(join_text(targets) + " = " + join_text(sources));
    }
}

/*  输出一次跳转

    输入: pending 是外层 if 之后紧接着要输出的汇合块, loop 是当前所在循环的头.
    按目标分四种情况:
      · 当前循环的头: continue.
      · 当前循环的出口: break.
      · pending: 什么都不写, 控制流自然落到 if 后面.
      · 其他: 目标只能从这里到达, 就地展开. */
void PythonWriter::write_jump(const BasicBlock* from, const BasicBlock* to,
                              const BasicBlock* pending, const BasicBlock* loop) {
    write_copies(from, to);
    if (loop != nullptr && to == loop) {
        write_line("continue");
    } else if (loop != nullptr && to == loop->follow) {
        write_line("break");
    } else if (to == pending) {
        // 分支里一行都没有时才需要占位.
        if (!lines_.back().empty() && lines_.back().back() == ':') {
            write_line("pass");
        }
    } else if (to->loop) {
        write_loop(to, pending, loop);
    } else {
        write_block(to, pending, loop);
    }
}

void PythonWriter::write_loop(const BasicBlock* header, const BasicBlock* pending,
                              const BasicBlock* outer) {
    write_line("while True:");
    ++depth_;
    write_block(header, nullptr, header);
    // 循环体末尾的 continue 是多余的.
    drop_line("continue");
    --depth_;
    if (header->follow != nullptr) {
        write_block(header->follow, pending, outer);
    }
}

void PythonWriter::write_fork(const BasicBlock* bb, const BasicBlock* pending,
                              const BasicBlock* loop) {
    const Value* fork = terminator(bb);
    const BasicBlock* yes = fork->blocks[0];
    const BasicBlock* no = fork->blocks[1];
    const string cond = condition(fork->ops[0]);

    // 循环条件: 不成立就退出, 循环体留在同一层缩进.
    if (loop != nullptr && no == loop->follow) {
        write_line("if not (" + cond + "):");
        ++depth_;
        write_jump(bb, no, nullptr, loop);
        --depth_;
        write_jump(bb, yes, pending, loop);
        return;
    }

    // 分支内部遇到汇合块就停下, 汇合块在 if 之后只输出一次.
    const BasicBlock* merge = fork->merge;
    const BasicBlock* inner = merge != nullptr ? merge : pending;
    write_line("if " + cond + ":");
    ++depth_;
    write_jump(bb, yes, inner, loop);
    --depth_;
    write_line("else:");
    const size_t start = lines_.size();
    ++depth_;
    write_jump(bb, no, inner, loop);
    const bool empty = lines_.size() == start + 1 && drop_line("pass");
    --depth_;
    if (empty) {
        drop_line("else:");
    }
    if (merge != nullptr) {
        write_block(merge, pending, loop);
    }
}

void PythonWriter::write_block(const BasicBlock* bb, const BasicBlock* pending,
                               const BasicBlock* loop) {
    for (const Value* x : bb->insts) {
        write_inst(x);
    }

    const Value* last = terminator(bb);
    switch (last->op) {
        case Opcode::RET:
            write_line(last->ops.empty() ? "return"
                                         : "return " + strip_parens(detached(last->ops[0])));
            break;
        case Opcode::BR: write_jump(bb, last->blocks[0], pending, loop); break;
        default: write_fork(bb, pending, loop); break;
    }
}

// ---------------------------------------------------------------- 定义

/*  函数入口: 读出隐式维度, 需要时检查形参形状.
    只有调用点无法静态证明, 或者处于 dynamic 模式时才生成检查. */
void PythonWriter::write_entry() {
    const bool check = dynamic_ || func_->entry_check;
    set<string> used;
    for (const Value* x : func_->blocks[0]->insts) {
        if (x->op == Opcode::DIM) {
            used.insert(x->text);
        }
    }

    for (size_t i = 0; check && i < func_->args.size(); ++i) {
        if (func_->arg_shapes[i].shaped) {
            const string rank = to_string(func_->arg_shapes[i].dims.size());
            write_line("rt.check_rank(" + value_name(func_->args[i]) + ", " + rank + ", \"" +
                       func_->name + " 的形参 " + func_->args[i]->hint + "\")");
        }
    }

    for (const string& name : func_->implicit_dims) {
        if (!check && used.count(name) == 0) {
            continue;
        }
        bool bound = false;
        for (size_t i = 0; !bound && i < func_->args.size(); ++i) {
            const vector<Poly>& dims = func_->arg_shapes[i].dims;
            for (size_t k = 0; !bound && k < dims.size(); ++k) {
                if (dims[k] == make_symbol(name)) {
                    write_line(mangle_name(name) + " = " + value_name(func_->args[i]) + ".shape[" +
                               to_string(k) + "]");
                    bound = true;
                }
            }
        }
    }

    for (size_t i = 0; check && i < func_->args.size(); ++i) {
        if (!func_->arg_shapes[i].shaped) {
            continue;
        }
        vector<string> dims;
        for (const Poly& dim : func_->arg_shapes[i].dims) {
            dims.push_back(dim.unknown ? "None" : dim_text(dim));
        }
        write_line("rt.check(" + value_name(func_->args[i]) + ", [" + join_text(dims) + "], \"" +
                   func_->name + " 的形参 " + func_->args[i]->hint + "\")");
    }
}

void PythonWriter::write_function(const Function* f, const string& name) {
    func_ = f;
    vector<string> params;
    if (f->layer != nullptr) {
        params.push_back("self");
    }
    for (const Value* arg : f->args) {
        params.push_back(value_name(arg));
    }

    write_line("def " + name + "(" + join_text(params) + "):");
    ++depth_;
    write_entry();
    write_block(f->blocks[0], nullptr, nullptr);
    if (drop_line("return") && !lines_.back().empty() && lines_.back().back() == ':') {
        write_line("pass");
    }
    --depth_;
    func_ = nullptr;
}

void PythonWriter::write_layer(const LayerInfo* layer) {
    vector<string> params = {"self"};
    for (const string& dim : layer->dims) {
        params.push_back(mangle_name(dim));
    }

    write_line("class " + mangle_name(layer->name) + "(torch.nn.Module):");
    ++depth_;
    write_line("def __init__(" + join_text(params) + "):");
    ++depth_;
    write_line("super().__init__()");
    for (const string& dim : layer->dims) {
        write_line("self." + mangle_name(dim) + " = " + mangle_name(dim));
    }
    for (const WeightInfo& weight : layer->weights) {
        vector<string> dims;
        for (const Poly& dim : weight.dims) {
            dims.push_back(dim_text(dim));
        }
        write_line("self." + mangle_name(weight.name) + " = rt.weight([" + join_text(dims) +
                   "], \"" + weight.init + "\"" +
                   (weight.scale.empty() ? "" : ", " + weight.scale) + ")");
    }
    for (const InstanceInfo* inst : layer->instances) {
        vector<string> args;
        for (const Poly& arg : inst->args) {
            args.push_back(dim_text(arg));
        }
        write_line("self." + mangle_name(inst->name) + " = " + mangle_name(inst->layer->name) +
                   "(" + join_text(args) + ")");
    }
    --depth_;
    write_gap(1);
    write_function(layer->forward, "forward");
    --depth_;
    write_gap(2);
}

void PythonWriter::write_module() {
    bool has_main = false;
    for (const Function* f : module_->funcs) {
        globals_.insert(mangle_name(f->name));
        has_main = has_main || f->name == "main";
    }
    for (const LayerInfo* layer : module_->layers) {
        globals_.insert(mangle_name(layer->name));
    }
    for (const InstanceInfo* inst : module_->instances) {
        globals_.insert(mangle_name(inst->name));
    }

    for (const char* line :
         {"# 由 ToyTensor 编译器生成, 不要手工修改.", "import math", "", "import torch",
          "import torch.nn.functional as F", "", "import toytensor_rt as rt", "",
          "if __name__ == \"__main__\":", "    rt.parse_options()", "", ""}) {
        write_line(line);
    }
    for (const LayerInfo* layer : module_->layers) {
        write_layer(layer);
    }
    for (const InstanceInfo* inst : module_->instances) {
        vector<string> args;
        for (const Poly& arg : inst->args) {
            args.push_back(dim_text(arg));
        }
        write_line(mangle_name(inst->name) + " = rt.register(" + mangle_name(inst->layer->name) +
                   "(" + join_text(args) + "))");
    }
    if (!module_->instances.empty()) {
        write_gap(2);
    }
    for (const Function* f : module_->funcs) {
        if (f->layer == nullptr) {
            write_function(f, mangle_name(f->name));
            write_gap(2);
        }
    }
    if (has_main) {
        write_line("if __name__ == \"__main__\":");
        write_line("    main()");
    }

    while (!lines_.empty() && lines_.back().empty()) {
        lines_.pop_back();
    }
    for (const string& line : lines_) {
        out_ << line << '\n';
    }
}

void generate_python(const Module* m, bool dynamic, ostream& out) {
    PythonWriter writer(m, dynamic, out);
    writer.write_module();
}

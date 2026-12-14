#include "headers/ir.h"

#include <algorithm>

using namespace std;

bool Shape::operator==(const Shape& other) const {
    return known == other.known && quiet == other.quiet && dims == other.dims;
}

string format_shape(const Shape& shape) {
    if (!shape.known) {
        return "[...]";
    }
    string text;
    for (const Poly& dim : shape.dims) {
        if (!text.empty()) {
            text += ", ";
        }
        text += format_poly(dim);
    }
    return "[" + text + "]";
}

// ---------------------------------------------------------------- 创建

string unique_name(Function* f, const string& hint) {
    if (hint.empty()) {
        while (true) {
            string name = "t" + to_string(f->name_count++);
            if (f->used_names.count(name) == 0) {
                f->used_names[name] = 0;
                return name;
            }
        }
    }

    if (f->used_names.count(hint) == 0) {
        f->used_names[hint] = 0;
        return hint;
    }
    while (true) {
        int index = ++f->used_names[hint];
        string name = hint + "_" + to_string(index);
        if (f->used_names.count(name) == 0) {
            f->used_names[name] = 0;
            return name;
        }
    }
}

BasicBlock* add_block(Function* f, const string& name) {
    BasicBlock* bb = new BasicBlock;
    bb->name = unique_name(f, name);
    bb->parent = f;
    f->blocks.push_back(bb);
    return bb;
}

Value* make_number(long long value) {
    Value* c = new Value;
    c->kind = ValueKind::CONST;
    c->type = IRType::INT;
    c->number = value;
    return c;
}

Value* make_real(double value, const string& text) {
    Value* c = new Value;
    c->kind = ValueKind::CONST;
    c->type = IRType::FLOAT;
    c->real = value;
    c->text = text;
    return c;
}

Value* make_inst(Opcode op, IRType type, Function* f, const string& hint) {
    Value* x = new Value;
    x->op = op;
    x->type = type;
    if (type != IRType::VOID) {
        x->name = unique_name(f, hint);
        x->hint = hint;
    }
    return x;
}

void renumber_values(Function* f) {
    f->used_names.clear();
    f->name_count = 0;
    for (Value* arg : f->args) {
        arg->name = unique_name(f, arg->hint);
    }
    for (BasicBlock* bb : f->blocks) {
        for (Value* x : bb->insts) {
            if (has_result(x)) {
                x->name = unique_name(f, x->hint);
            }
        }
    }
}

// ---------------------------------------------------------------- 修改

void remove_user(Value* v, Value* inst) {
    auto found = find(v->users.begin(), v->users.end(), inst);
    if (found != v->users.end()) {
        v->users.erase(found);
    }
}

void add_operand(Value* inst, Value* v) {
    inst->ops.push_back(v);
    v->users.push_back(inst);
}

void set_operand(Value* inst, int i, Value* v) {
    remove_user(inst->ops[i], inst);
    inst->ops[i] = v;
    v->users.push_back(inst);
}

void replace_uses(Value* from, Value* to) {
    if (to->kind == ValueKind::INST && to->hint.empty()) {
        to->hint = from->hint;
    }

    // 先拷一份, 下面会改 from->users.
    const vector<Value*> users = from->users;
    for (Value* user : users) {
        for (int i = 0; i < (int)user->ops.size(); ++i) {
            if (user->ops[i] == from) {
                set_operand(user, i, to);
            }
        }
    }
}

void erase_inst(Value* inst) {
    for (Value* op : inst->ops) {
        remove_user(op, inst);
    }
    inst->ops.clear();

    BasicBlock* bb = inst->parent;
    if (bb == nullptr) {
        return;
    }
    auto found = find(bb->insts.begin(), bb->insts.end(), inst);
    if (found != bb->insts.end()) {
        bb->insts.erase(found);
    }
    inst->parent = nullptr;
}

bool is_terminator(const Value* inst) {
    return inst->op == Opcode::BR || inst->op == Opcode::CONDBR || inst->op == Opcode::RET;
}

Value* terminator(const BasicBlock* bb) {
    if (bb->insts.empty() || !is_terminator(bb->insts.back())) {
        return nullptr;
    }
    return bb->insts.back();
}

vector<BasicBlock*> successors(const BasicBlock* bb) {
    vector<BasicBlock*> found;
    const Value* last = terminator(bb);
    if (last == nullptr) {
        return found;
    }
    for (BasicBlock* target : last->blocks) {
        if (find(found.begin(), found.end(), target) == found.end()) {
            found.push_back(target);
        }
    }
    return found;
}

vector<BasicBlock*> predecessors(const BasicBlock* bb) {
    vector<BasicBlock*> found;
    for (BasicBlock* other : bb->parent->blocks) {
        for (const BasicBlock* target : successors(other)) {
            if (target == bb) {
                found.push_back(other);
                break;
            }
        }
    }
    return found;
}

bool is_pure(const Value* x) {
    if (x->kind != ValueKind::INST) {
        return false;
    }
    switch (x->op) {
        case Opcode::ADD:
        case Opcode::SUB:
        case Opcode::MUL:
        case Opcode::DIV:
        case Opcode::MOD:
        case Opcode::CMP:
        case Opcode::NOT:
        case Opcode::TOFLOAT:
        case Opcode::MATMUL:
        case Opcode::WEIGHT:
        case Opcode::DIM:
        case Opcode::PHI: return true;
        case Opcode::BUILTIN:
            // 未证明安全的下标、切片可能在运行时抛错, 即使返回值未使用也要保留.
            if (x->builtin->id == BuiltinId::SLICE || x->builtin->id == BuiltinId::EMBEDDING ||
                x->builtin->id == BuiltinId::CROSS_ENTROPY || x->builtin->id == BuiltinId::TAKE ||
                x->builtin->id == BuiltinId::REPLACE)
                return false;
            return x->builtin->pure;
        default: return false;
    }
}

bool has_result(const Value* x) {
    return x->kind == ValueKind::INST && !x->name.empty();
}

// ---------------------------------------------------------------- 打印

const char* type_text(IRType type) {
    switch (type) {
        case IRType::VOID: return "void";
        case IRType::INT: return "int";
        case IRType::FLOAT: return "float";
        case IRType::TENSOR: return "Tensor";
        case IRType::INDEX: return "Index";
        case IRType::TEXT: return "text";
        case IRType::PTR: return "ptr";
    }
    return "?";
}

const char* opcode_text(const Value* x) {
    static const char* preds[] = {"cmp eq", "cmp ne", "cmp lt", "cmp gt", "cmp le", "cmp ge"};
    switch (x->op) {
        case Opcode::ADD: return "add";
        case Opcode::SUB: return "sub";
        case Opcode::MUL: return "mul";
        case Opcode::DIV: return "div";
        case Opcode::MOD: return "mod";
        case Opcode::CMP: return preds[(int)x->pred];
        case Opcode::NOT: return "not";
        case Opcode::TOFLOAT: return "tofloat";
        case Opcode::MATMUL: return "matmul";
        case Opcode::BUILTIN: return x->builtin->name.c_str();
        case Opcode::CALL: return "call";
        case Opcode::WEIGHT: return "weight";
        case Opcode::DIM: return "dim";
        case Opcode::ASSERT: return "assert";
        case Opcode::ALLOCA: return "alloca";
        case Opcode::LOAD: return "load";
        case Opcode::STORE: return "store";
        case Opcode::BR: return "br";
        case Opcode::CONDBR: return "condbr";
        case Opcode::RET: return "ret";
        case Opcode::PHI: return "phi";
    }
    return "?";
}

string format_value(const Value* v) {
    switch (v->kind) {
        case ValueKind::CONST: return v->type == IRType::INT ? to_string(v->number) : v->text;
        case ValueKind::UNKNOWN: return "?";
        case ValueKind::UNDEF: return "undef";
        case ValueKind::ARG:
        case ValueKind::INST: return "%" + v->name;
    }
    return "?";
}

/* 张量类型后附静态形状, 其他类型只写名字. */
string format_type(const Value* v) {
    string text = type_text(v->type);
    const bool tensor = v->type == IRType::TENSOR || v->type == IRType::INDEX;
    if (tensor && v->reached) {
        text += format_shape(v->shape);
    }
    return text;
}

void print_inst(const Value* x, ostream& out) {
    out << "  ";
    if (has_result(x)) {
        out << '%' << x->name << " = ";
    }
    out << opcode_text(x);

    if (x->op == Opcode::CALL) {
        out << " @" << (x->instance ? x->instance->name : x->callee->name);
    }
    if (x->op == Opcode::WEIGHT || x->op == Opcode::DIM) {
        out << ' ' << x->text;
    }

    for (size_t i = 0; i < x->ops.size(); ++i) {
        out << (i == 0 ? " " : ", ");
        if (x->op == Opcode::PHI) {
            out << '[' << format_value(x->ops[i]) << ", " << x->blocks[i]->name << ']';
        } else {
            out << format_value(x->ops[i]);
        }
    }
    if (x->op == Opcode::BR || x->op == Opcode::CONDBR) {
        for (size_t i = 0; i < x->blocks.size(); ++i) {
            out << (i == 0 && x->ops.empty() ? " " : ", ") << x->blocks[i]->name;
        }
    }
    if (x->merge != nullptr) {
        out << " merge " << x->merge->name;
    }
    if (has_result(x)) {
        out << " : " << format_type(x);
    }
    out << '\n';
}

void print_function(const Function* f, ostream& out) {
    out << "\nfunc @" << f->name << '(';
    for (size_t i = 0; i < f->args.size(); ++i) {
        if (i > 0) {
            out << ", ";
        }
        out << '%' << f->args[i]->name << ": " << format_type(f->args[i]);
    }
    out << ") -> " << type_text(f->ret_type);
    if (f->ret_shape.shaped) {
        Shape shape;
        shape.known = true;
        shape.dims = f->ret_shape.dims;
        out << format_shape(shape);
    }
    out << " {\n";

    for (const BasicBlock* bb : f->blocks) {
        out << bb->name << ':';
        if (bb->loop) {
            out << "  ; loop";
            if (bb->follow != nullptr) {
                out << " follow " << bb->follow->name;
            }
        }
        out << '\n';
        for (const Value* x : bb->insts) {
            print_inst(x, out);
        }
    }
    out << "}\n";
}

/* 把一组维度写成方括号列表. */
string format_dims(const vector<Poly>& dims) {
    Shape shape;
    shape.known = true;
    shape.dims = dims;
    return format_shape(shape);
}

void print_module(const Module* m, ostream& out) {
    for (const LayerInfo* layer : m->layers) {
        out << "layer " << layer->name << '(';
        for (size_t i = 0; i < layer->dims.size(); ++i) {
            out << (i > 0 ? ", " : "") << layer->dims[i];
        }
        out << ") {\n";
        for (const WeightInfo& weight : layer->weights) {
            out << "  weight " << weight.name << " : " << format_dims(weight.dims) << ' '
                << weight.init << (weight.scale.empty() ? "" : " " + weight.scale) << '\n';
        }
        for (const InstanceInfo* inst : layer->instances) {
            out << "  instance " << inst->name << " = " << inst->layer->name
                << format_dims(inst->args) << '\n';
        }
        out << "}\n";
    }
    for (const InstanceInfo* inst : m->instances) {
        out << "instance " << inst->name << " = " << inst->layer->name << format_dims(inst->args)
            << '\n';
    }
    for (const Function* f : m->funcs) {
        print_function(f, out);
    }
}

// ---------------------------------------------------------------- 检查

/* 检查一个块, 把问题写到 err, 返回是否合法. */
bool verify_block(const BasicBlock* bb, bool entry, ostream& err) {
    const string where = "IR 不合法: @" + bb->parent->name + " " + bb->name + ": ";
    if (terminator(bb) == nullptr) {
        err << where << "没有以终结指令结尾\n";
        return false;
    }

    vector<BasicBlock*> preds = predecessors(bb);
    sort(preds.begin(), preds.end());
    bool phi_area = true;
    bool alloca_area = entry;

    for (size_t i = 0; i < bb->insts.size(); ++i) {
        const Value* x = bb->insts[i];
        if (x->parent != bb) {
            err << where << "指令的 parent 不对\n";
            return false;
        }
        if (is_terminator(x) && i + 1 != bb->insts.size()) {
            err << where << "终结指令出现在块中间\n";
            return false;
        }

        if (x->op == Opcode::PHI) {
            vector<BasicBlock*> sources = x->blocks;
            sort(sources.begin(), sources.end());
            if (!phi_area || x->ops.size() != x->blocks.size() || sources != preds) {
                err << where << "phi %" << x->name << " 的位置或入边不对\n";
                return false;
            }
        } else {
            phi_area = false;
        }

        if (x->op == Opcode::ALLOCA && !alloca_area) {
            err << where << "alloca 不在入口块开头\n";
            return false;
        }
        alloca_area = alloca_area && x->op == Opcode::ALLOCA;

        for (const Value* op : x->ops) {
            if (op->kind == ValueKind::INST && op->parent == nullptr) {
                err << where << "用到了已删除的指令 %" << op->name << '\n';
                return false;
            }
        }
    }
    return true;
}

bool verify_module(const Module* m, ostream& err) {
    bool valid = true;
    for (const Function* f : m->funcs) {
        for (const BasicBlock* bb : f->blocks) {
            valid = verify_block(bb, bb == f->blocks[0], err) && valid;
        }
    }
    return valid;
}

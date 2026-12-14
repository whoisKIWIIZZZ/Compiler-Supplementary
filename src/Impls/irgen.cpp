#include "headers/irgen.h"

#include <map>
#include <unordered_map>

#include "headers/ir_util.h"
#include "headers/mem2reg.h"
#include "headers/pygen.h"
using namespace std;

/* 一个名字在 IR 里对应的东西. 各字段按名字的种类使用, 其余为空. */
struct Slot {
    Value* alloca = nullptr;                // 可变变量
    Value* direct = nullptr;                // 维度变量, 直接就是一个值
    const Expression* constant = nullptr;   // 全局常量的初值, 用到时就地展开
    Type constant_type = Type::INT;
    const WeightInfo* weight = nullptr;
    InstanceInfo* instance = nullptr;
    Function* func = nullptr;

    // 变量声明里的形状标注. 标注对变量的整个生命期有效, 每次赋值都要满足.
    bool shaped = false;
    vector<Value*> dims;
};

struct LoopContext {
    BasicBlock* header = nullptr;
    BasicBlock* follow = nullptr;
};

class IRGenerator {
  public:
    Module* generate(const Unit* unit);

  private:
    Module* module_ = new Module;
    Function* func_ = nullptr;
    const Func* source_ = nullptr;
    BasicBlock* block_ = nullptr;
    vector<unordered_map<string, Slot>> scopes_;
    vector<LoopContext> loops_;
    map<string, LayerInfo*> layers_;

    Slot* lookup(const string& name);
    Poly lower_poly(const Expression* expr);
    vector<Poly> lower_polys(const vector<Expression*>& dims);
    string scale_text(const Expression* expr);
    Function* create_function(const Func* fn, const string& name);
    InstanceInfo* create_instance(const Instance* inst);
    void lower_layer(const Layer* layer);
    void lower_function(const Func* fn, Function* f);
    void bind_dimension(const string& name);

    Value* emit(Opcode op, IRType type, const vector<Value*>& ops, SourceLoc loc);
    void emit_branch(BasicBlock* target, SourceLoc loc);
    void emit_fork(Value* cond, BasicBlock* yes, BasicBlock* no, BasicBlock* merge, SourceLoc loc);
    Value* create_alloca(IRType type, const string& hint, SourceLoc loc);
    Value* convert(Value* v, IRType want);
    Value* emit_assert(Value* v, const vector<Value*>& dims, const string& purpose, SourceLoc loc);
    vector<Value*> lower_dims(const vector<Expression*>& dims);

    Value* lower_expression(const Expression* expr);
    Value* lower_variable(const Expression* expr);
    Value* lower_unary(const Expression* expr);
    Value* lower_binary(const Expression* expr);
    Value* lower_logical(const Expression* expr);
    Value* lower_call(const Expression* expr);
    Value* lower_builtin(const Expression* expr);

    void lower_statement(const Statement* stmt);
    void lower_scoped(const Statement* stmt);
    void lower_decl(const Statement* stmt);
    void lower_assign(const Statement* stmt);
    void lower_return(const Statement* stmt);
    void lower_if(const Statement* stmt);
    void lower_while(const Statement* stmt);
};

IRType lower_type(Type type) {
    switch (type) {
        case Type::INT:
        case Type::DIM: return IRType::INT;
        case Type::FLOAT: return IRType::FLOAT;
        case Type::TENSOR: return IRType::TENSOR;
        case Type::INDEX: return IRType::INDEX;
        case Type::STRING: return IRType::TEXT;
        default: return IRType::VOID;
    }
}

Slot* IRGenerator::lookup(const string& name) {
    for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope) {
        auto found = scope->find(name);
        if (found != scope->end()) {
            return &found->second;
        }
    }
    return nullptr;
}

/* 把签名里的维度表达式求成多项式. 全局常量展开成它的值, 维度变量成为符号. */
Poly IRGenerator::lower_poly(const Expression* expr) {
    switch (expr->kind) {
        case ExpKind::NUMBER: return make_poly(expr->value);
        case ExpKind::VARIABLE: {
            const Slot* slot = lookup(expr->name);
            if (slot != nullptr && slot->constant != nullptr) {
                return lower_poly(slot->constant);
            }
            return make_symbol(expr->name);
        }
        case ExpKind::UNARY: {
            const Poly operand = lower_poly(expr->lhs);
            if (expr->unary_op == UnaryOp::MINUS) {
                return make_poly(0) - operand;
            }
            return expr->unary_op == UnaryOp::PLUS ? operand : unknown_poly();
        }
        case ExpKind::BINARY: {
            const Poly left = lower_poly(expr->lhs);
            const Poly right = lower_poly(expr->rhs);
            switch (expr->binary_op) {
                case BinaryOp::ADD: return left + right;
                case BinaryOp::SUB: return left - right;
                case BinaryOp::MUL: return left * right;
                case BinaryOp::DIV: return divide_floor(left, right);
                case BinaryOp::MOD: return left - right * divide_floor(left, right);
                default: return unknown_poly();
            }
        }
        default: return unknown_poly();
    }
}

vector<Poly> IRGenerator::lower_polys(const vector<Expression*>& dims) {
    vector<Poly> polys;
    for (const Expression* dim : dims) {
        polys.push_back(lower_poly(dim));
    }
    return polys;
}

/* 初始化尺度写成 Python 表达式. 语义分析保证只会遇到这里列出的节点. */
string IRGenerator::scale_text(const Expression* expr) {
    switch (expr->kind) {
        case ExpKind::NUMBER: return to_string(expr->value);
        case ExpKind::VARIABLE: {
            const Slot* slot = lookup(expr->name);
            if (slot != nullptr && slot->constant != nullptr) {
                return scale_text(slot->constant);
            }
            return mangle_name(expr->name);
        }
        case ExpKind::UNARY:
            return string(expr->unary_op == UnaryOp::MINUS ? "(-" : "(+") + scale_text(expr->lhs) +
                   ")";
        case ExpKind::BINARY: {
            string op = binary_name(expr->binary_op);
            if (expr->binary_op == BinaryOp::DIV && expr->type == Type::INT) {
                op = "//";
            }
            return "(" + scale_text(expr->lhs) + " " + op + " " + scale_text(expr->rhs) + ")";
        }
        case ExpKind::CALL: return "math.sqrt(" + scale_text(expr->args[0]) + ")";
        default: return expr->name;
    }
}

/* 建函数对象并填好签名, 函数体留到 lower_function 再生成, 这样函数可以先用后定义. */
Function* IRGenerator::create_function(const Func* fn, const string& name) {
    Function* f = new Function;
    f->name = name;
    f->loc = fn->loc;
    f->ret_type = lower_type(fn->ret.kind);
    f->ret_shape = {fn->ret.shaped, lower_polys(fn->ret.dims)};
    f->implicit_dims = fn->implicit_dims;

    for (const Parameter& param : fn->params) {
        Value* arg = new Value;
        arg->kind = ValueKind::ARG;
        arg->type = lower_type(param.spec.kind);
        arg->loc = param.loc;
        arg->hint = param.name;
        arg->name = unique_name(f, param.name);
        f->args.push_back(arg);
        f->arg_shapes.push_back({param.spec.shaped, lower_polys(param.spec.dims)});
        f->dim_args.push_back(param.spec.kind == Type::DIM);
    }
    return f;
}

InstanceInfo* IRGenerator::create_instance(const Instance* inst) {
    InstanceInfo* info = new InstanceInfo;
    info->name = inst->name;
    info->layer = layers_.at(inst->layer);
    info->args = lower_polys(inst->args);
    info->loc = inst->loc;

    Slot slot;
    slot.instance = info;
    slot.func = info->layer->forward;
    scopes_.back()[inst->name] = slot;
    return info;
}

Module* IRGenerator::generate(const Unit* unit) {
    scopes_.emplace_back();
    for (const Statement* stmt : unit->consts) {
        Slot slot;
        slot.constant = stmt->expr;
        slot.constant_type = stmt->spec.kind;
        scopes_.back()[stmt->name] = slot;
    }

    vector<Function*> created;
    for (const Func* fn : unit->funcs) {
        Slot slot;
        slot.func = create_function(fn, fn->name);
        scopes_.back()[fn->name] = slot;
        created.push_back(slot.func);
    }
    for (const Layer* layer : unit->layers) {
        lower_layer(layer);
    }
    for (const Instance* inst : unit->instances) {
        module_->instances.push_back(create_instance(inst));
    }
    for (size_t i = 0; i < created.size(); ++i) {
        lower_function(unit->funcs[i], created[i]);
    }
    return module_;
}

void IRGenerator::lower_layer(const Layer* layer) {
    LayerInfo* info = new LayerInfo;
    info->name = layer->name;
    scopes_.emplace_back();
    for (const Parameter& dim : layer->dims) {
        info->dims.push_back(dim.name);
    }

    info->weights.reserve(layer->weights.size());
    for (const Weight* weight : layer->weights) {
        // 没写初始化方式时: 向量通常是偏置, 取 0; 矩阵和卷积核取 kaiming.
        string init = weight->init;
        if (init.empty()) {
            init = weight->spec.dims.size() <= 1 ? "zeros" : "kaiming";
        }
        const string scale = weight->scale ? scale_text(weight->scale) : "";
        info->weights.push_back(
            {weight->name, init, weight->loc, lower_polys(weight->spec.dims), scale});

        Slot slot;
        slot.weight = &info->weights.back();
        scopes_.back()[weight->name] = slot;
    }
    for (const Instance* inst : layer->instances) {
        info->instances.push_back(create_instance(inst));
    }

    const Func* forward = layer->methods[0];
    info->forward = create_function(forward, layer->name + ".forward");
    info->forward->layer = info;
    lower_function(forward, info->forward);

    scopes_.pop_back();
    layers_[layer->name] = info;
    module_->layers.push_back(info);
}

/* 在入口块读出一个维度变量. 没用到的会被死代码消除删掉. */
void IRGenerator::bind_dimension(const string& name) {
    Value* dim = emit(Opcode::DIM, IRType::INT, {}, func_->loc);
    dim->text = name;
    dim->hint = name;
    Slot slot;
    slot.direct = dim;
    scopes_.back()[name] = slot;
}

/*  生成一个函数体

    过程:
      · 入口块依次读出层的维度和隐式维度, 再把其余形参存进 alloca.
      · 翻译语句. 函数尾部没有终结指令时补一条 ret, 语义分析保证只有 void 函数会这样.
      · 删掉 return / break 之后产生的不可达块, 再做 mem2reg. */
void IRGenerator::lower_function(const Func* fn, Function* f) {
    func_ = f;
    source_ = fn;
    block_ = add_block(f, "entry");
    scopes_.emplace_back();

    if (f->layer != nullptr) {
        for (const string& name : f->layer->dims) {
            bind_dimension(name);
        }
    }
    for (const string& name : f->implicit_dims) {
        bind_dimension(name);
    }
    for (size_t i = 0; i < f->args.size(); ++i) {
        if (f->dim_args[i]) {
            Slot slot;
            slot.direct = f->args[i];
            scopes_.back()[fn->params[i].name] = slot;
        }
    }
    for (size_t i = 0; i < f->args.size(); ++i) {
        const Parameter& param = fn->params[i];
        if (f->dim_args[i]) {
            continue;
        }
        Slot slot;
        slot.alloca = create_alloca(f->args[i]->type, param.name, param.loc);
        slot.shaped = param.spec.shaped;
        slot.dims = lower_dims(param.spec.dims);
        emit(Opcode::STORE, IRType::VOID, {f->args[i], slot.alloca}, param.loc);
        scopes_.back()[param.name] = slot;
    }

    for (const Statement* stmt : fn->body->stmts) {
        lower_statement(stmt);
    }
    if (terminator(block_) == nullptr) {
        emit(Opcode::RET, IRType::VOID, {}, fn->body->rbrace_loc);
    }

    scopes_.pop_back();
    prune_blocks(f);
    mem2reg(f);
    module_->funcs.push_back(f);
}

// ---------------------------------------------------------------- 指令

Value* IRGenerator::emit(Opcode op, IRType type, const vector<Value*>& ops, SourceLoc loc) {
    Value* x = make_inst(op, type, func_, "");
    x->loc = loc;
    for (Value* v : ops) {
        add_operand(x, v);
    }
    append_inst(block_, x);
    return x;
}

void IRGenerator::emit_branch(BasicBlock* target, SourceLoc loc) {
    Value* jump = emit(Opcode::BR, IRType::VOID, {}, loc);
    jump->blocks = {target};
}

void IRGenerator::emit_fork(Value* cond, BasicBlock* yes, BasicBlock* no, BasicBlock* merge,
                            SourceLoc loc) {
    Value* fork = emit(Opcode::CONDBR, IRType::VOID, {cond}, loc);
    fork->blocks = {yes, no};
    fork->merge = merge;
}

/* alloca 统一放在入口块开头, 连续排列. */
Value* IRGenerator::create_alloca(IRType type, const string& hint, SourceLoc loc) {
    Value* slot = make_inst(Opcode::ALLOCA, IRType::PTR, func_, hint);
    slot->elem = type;
    slot->loc = loc;

    BasicBlock* entry = func_->blocks[0];
    size_t at = 0;
    while (at < entry->insts.size() && entry->insts[at]->op == Opcode::ALLOCA) {
        ++at;
    }
    slot->parent = entry;
    entry->insts.insert(entry->insts.begin() + at, slot);
    return slot;
}

/* 隐式转换, 语义分析保证只会是 int 到 float. */
Value* IRGenerator::convert(Value* v, IRType want) {
    if (v->type == IRType::INT && want == IRType::FLOAT) {
        return emit(Opcode::TOFLOAT, IRType::FLOAT, {v}, v->loc);
    }
    return v;
}

Value* IRGenerator::emit_assert(Value* v, const vector<Value*>& dims, const string& purpose,
                                SourceLoc loc) {
    vector<Value*> ops = {v};
    ops.insert(ops.end(), dims.begin(), dims.end());
    Value* check = emit(Opcode::ASSERT, v->type, ops, loc);
    check->purpose = purpose;
    return check;
}

vector<Value*> IRGenerator::lower_dims(const vector<Expression*>& dims) {
    vector<Value*> values;
    for (const Expression* dim : dims) {
        if (dim->kind == ExpKind::UNKNOWN) {
            Value* unknown = new Value;
            unknown->kind = ValueKind::UNKNOWN;
            values.push_back(unknown);
        } else {
            values.push_back(lower_expression(dim));
        }
    }
    return values;
}

// ---------------------------------------------------------------- 表达式

Value* IRGenerator::lower_expression(const Expression* expr) {
    switch (expr->kind) {
        case ExpKind::NUMBER: {
            Value* number = make_number(expr->value);
            number->loc = expr->loc;
            return number;
        }
        case ExpKind::REAL: {
            Value* real = make_real(expr->real, expr->name);
            real->loc = expr->loc;
            return real;
        }
        case ExpKind::TEXT: {
            Value* text = new Value;
            text->kind = ValueKind::CONST;
            text->type = IRType::TEXT;
            text->text = expr->name;
            return text;
        }
        case ExpKind::VARIABLE: return lower_variable(expr);
        case ExpKind::UNARY: return lower_unary(expr);
        case ExpKind::BINARY: return lower_binary(expr);
        case ExpKind::CALL:
            return expr->builtin != nullptr ? lower_builtin(expr) : lower_call(expr);
        case ExpKind::SHAPE:
        case ExpKind::UNKNOWN: break;
    }
    return nullptr;
}

Value* IRGenerator::lower_variable(const Expression* expr) {
    const Slot* slot = lookup(expr->name);
    if (slot->direct != nullptr) {
        return slot->direct;
    }
    if (slot->constant != nullptr) {
        return convert(lower_expression(slot->constant), lower_type(slot->constant_type));
    }
    if (slot->weight != nullptr) {
        Value* weight = emit(Opcode::WEIGHT, IRType::TENSOR, {}, expr->loc);
        weight->text = slot->weight->name;
        return weight;
    }
    return emit(Opcode::LOAD, slot->alloca->elem, {slot->alloca}, expr->loc);
}

Value* IRGenerator::lower_unary(const Expression* expr) {
    Value* operand = lower_expression(expr->lhs);
    switch (expr->unary_op) {
        case UnaryOp::PLUS: return operand;
        case UnaryOp::MINUS:
            return emit(Opcode::SUB, operand->type, {make_number(0), operand}, expr->loc);
        case UnaryOp::NOT: return emit(Opcode::NOT, IRType::INT, {operand}, expr->loc);
    }
    return operand;
}

Value* IRGenerator::lower_binary(const Expression* expr) {
    static const map<BinaryOp, Opcode> arithmetic = {
        {BinaryOp::ADD, Opcode::ADD}, {BinaryOp::SUB, Opcode::SUB},
        {BinaryOp::MUL, Opcode::MUL}, {BinaryOp::DIV, Opcode::DIV},
        {BinaryOp::MOD, Opcode::MOD}, {BinaryOp::MATMUL, Opcode::MATMUL},
    };
    static const map<BinaryOp, CmpPred> relations = {
        {BinaryOp::LT, CmpPred::LT}, {BinaryOp::GT, CmpPred::GT}, {BinaryOp::LE, CmpPred::LE},
        {BinaryOp::GE, CmpPred::GE}, {BinaryOp::EQ, CmpPred::EQ}, {BinaryOp::NE, CmpPred::NE},
    };

    if (expr->binary_op == BinaryOp::AND || expr->binary_op == BinaryOp::OR) {
        return lower_logical(expr);
    }

    Value* left = lower_expression(expr->lhs);
    Value* right = lower_expression(expr->rhs);
    auto relation = relations.find(expr->binary_op);
    if (relation != relations.end()) {
        Value* result = emit(Opcode::CMP, IRType::INT, {left, right}, expr->loc);
        result->pred = relation->second;
        return result;
    }
    return emit(arithmetic.at(expr->binary_op), lower_type(expr->type), {left, right}, expr->loc);
}

/*  短路求值

    用一个临时变量存结果: 先放左边的真假值, 只有左边不能决定结果时才进入 rhs 块重算.
    a && b 在 a 为真时才算 b, a || b 在 a 为假时才算 b. */
Value* IRGenerator::lower_logical(const Expression* expr) {
    Value* slot = create_alloca(IRType::INT, "", expr->loc);
    Value* left = lower_expression(expr->lhs);
    Value* truth = emit(Opcode::CMP, IRType::INT, {left, make_number(0)}, expr->loc);
    truth->pred = CmpPred::NE;
    emit(Opcode::STORE, IRType::VOID, {truth, slot}, expr->loc);

    BasicBlock* rhs = add_block(func_, "rhs");
    BasicBlock* merge = add_block(func_, "logic_end");
    if (expr->binary_op == BinaryOp::AND) {
        emit_fork(truth, rhs, merge, merge, expr->loc);
    } else {
        emit_fork(truth, merge, rhs, merge, expr->loc);
    }

    block_ = rhs;
    Value* right = lower_expression(expr->rhs);
    Value* second = emit(Opcode::CMP, IRType::INT, {right, make_number(0)}, expr->loc);
    second->pred = CmpPred::NE;
    emit(Opcode::STORE, IRType::VOID, {second, slot}, expr->loc);
    emit_branch(merge, expr->loc);

    block_ = merge;
    return emit(Opcode::LOAD, IRType::INT, {slot}, expr->loc);
}

Value* IRGenerator::lower_call(const Expression* expr) {
    const Slot slot = *lookup(expr->name);
    vector<Value*> args;
    for (size_t i = 0; i < expr->args.size(); ++i) {
        Value* arg = lower_expression(expr->args[i]);
        args.push_back(convert(arg, slot.func->args[i]->type));
    }

    Value* call = emit(Opcode::CALL, slot.func->ret_type, args, expr->loc);
    call->callee = slot.func;
    call->instance = slot.instance;
    return call;
}

/* 内建调用. 形状列表实参展开成多个整数操作数. */
Value* IRGenerator::lower_builtin(const Expression* expr) {
    vector<Value*> args;
    for (size_t i = 0; i < expr->args.size(); ++i) {
        const Expression* arg = expr->args[i];
        if (arg->kind == ExpKind::SHAPE) {
            for (const Expression* dim : arg->args) {
                args.push_back(lower_expression(dim));
            }
            continue;
        }

        Value* v = lower_expression(arg);
        if (i < expr->builtin->params.size() && expr->builtin->params[i] == 'f') {
            v = convert(v, IRType::FLOAT);
        }
        args.push_back(v);
    }

    Value* call = emit(Opcode::BUILTIN, lower_type(expr->type), args, expr->loc);
    call->builtin = expr->builtin;
    return call;
}

// ---------------------------------------------------------------- 语句

void IRGenerator::lower_scoped(const Statement* stmt) {
    scopes_.emplace_back();
    lower_statement(stmt);
    scopes_.pop_back();
}

void IRGenerator::lower_statement(const Statement* stmt) {
    switch (stmt->kind) {
        case StatementKind::BLOCK:
            scopes_.emplace_back();
            for (const Statement* child : stmt->stmts) {
                lower_statement(child);
            }
            scopes_.pop_back();
            break;
        case StatementKind::EMPTY: break;
        case StatementKind::EXPR: lower_expression(stmt->expr); break;
        case StatementKind::DECL: lower_decl(stmt); break;
        case StatementKind::ASSIGN: lower_assign(stmt); break;
        case StatementKind::IF: lower_if(stmt); break;
        case StatementKind::WHILE: lower_while(stmt); break;
        case StatementKind::RETURN: lower_return(stmt); break;
        case StatementKind::BREAK:
        case StatementKind::CONTINUE: {
            const LoopContext loop = loops_.back();
            emit_branch(stmt->kind == StatementKind::BREAK ? loop.follow : loop.header, stmt->loc);
            // 后面的语句不可达, 放进一个没有前驱的块, 之后统一删掉.
            block_ = add_block(func_, "dead");
            break;
        }
    }
}

void IRGenerator::lower_decl(const Statement* stmt) {
    Value* value = convert(lower_expression(stmt->expr), lower_type(stmt->spec.kind));
    Slot slot;
    slot.shaped = stmt->spec.shaped;
    slot.dims = lower_dims(stmt->spec.dims);
    if (slot.shaped) {
        value = emit_assert(value, slot.dims, "变量 " + stmt->name, stmt->loc);
    }
    if (value->kind == ValueKind::INST && value->hint.empty()) {
        value->hint = stmt->name;
    }

    slot.alloca = create_alloca(lower_type(stmt->spec.kind), stmt->name, stmt->loc);
    emit(Opcode::STORE, IRType::VOID, {value, slot.alloca}, stmt->loc);
    scopes_.back()[stmt->name] = slot;
}

void IRGenerator::lower_assign(const Statement* stmt) {
    Value* value = lower_expression(stmt->expr);
    const Slot slot = *lookup(stmt->name);
    value = convert(value, slot.alloca->elem);
    if (slot.shaped) {
        value = emit_assert(value, slot.dims, "变量 " + stmt->name, stmt->loc);
    }
    if (value->kind == ValueKind::INST && value->hint.empty()) {
        value->hint = stmt->name;
    }
    emit(Opcode::STORE, IRType::VOID, {value, slot.alloca}, stmt->loc);
}

void IRGenerator::lower_return(const Statement* stmt) {
    vector<Value*> ops;
    if (stmt->expr) {
        Value* value = convert(lower_expression(stmt->expr), func_->ret_type);
        if (source_->ret.shaped) {
            value = emit_assert(value, lower_dims(source_->ret.dims), "返回值", stmt->expr->loc);
        }
        ops.push_back(value);
    }
    emit(Opcode::RET, IRType::VOID, ops, stmt->loc);
    block_ = add_block(func_, "dead");
}

void IRGenerator::lower_if(const Statement* stmt) {
    Value* cond = lower_expression(stmt->cond);
    BasicBlock* yes = add_block(func_, "then");
    BasicBlock* no = stmt->else_stmt ? add_block(func_, "else") : nullptr;
    BasicBlock* merge = add_block(func_, "if_end");
    emit_fork(cond, yes, no ? no : merge, merge, stmt->loc);

    block_ = yes;
    lower_scoped(stmt->then_stmt);
    emit_branch(merge, stmt->loc);
    if (no != nullptr) {
        block_ = no;
        lower_scoped(stmt->else_stmt);
        emit_branch(merge, stmt->loc);
    }
    block_ = merge;
}

void IRGenerator::lower_while(const Statement* stmt) {
    BasicBlock* header = add_block(func_, "loop");
    BasicBlock* body = add_block(func_, "body");
    BasicBlock* follow = add_block(func_, "loop_end");
    header->loop = true;
    header->follow = follow;
    emit_branch(header, stmt->loc);

    block_ = header;
    Value* cond = lower_expression(stmt->cond);
    emit_fork(cond, body, follow, nullptr, stmt->loc);

    block_ = body;
    loops_.push_back({header, follow});
    lower_scoped(stmt->body);
    loops_.pop_back();
    emit_branch(header, stmt->loc);
    block_ = follow;
}

Module* generate_ir(const Unit* unit) {
    IRGenerator generator;
    return generator.generate(unit);
}

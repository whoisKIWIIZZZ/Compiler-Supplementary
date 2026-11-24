/*  第三部分 · AST -> LLVM IR. 函数与网页第三部分的算法一一对应.
    变量一律 alloca / load / store, phi 留给第五部分的 mem2reg. */
#include "headers/irgen.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "headers/ir_builder.h"
using namespace std;

// ---------------------------------------------------------------- 算法 1: 作用域栈

/* 作用域栈, 每层是 变量名 -> 它的 alloca. 栈底是函数最外层 (形参与函数体共用). */
struct SymbolTable {
    vector<map<string, Value*>> scopes;
};

/* 进入一个新的块作用域. */
void push_scope(SymbolTable& st) {
    st.scopes.push_back({});
}

/* 离开当前块作用域, 里面声明的名字随之失效. */
void pop_scope(SymbolTable& st) {
    st.scopes.pop_back();
}

/* 在当前作用域登记 name -> addr. 同名时覆盖, 重复声明由语义分析负责报错. */
void declare(SymbolTable& st, const string& name, Value* addr) {
    map<string, Value*>& scope = st.scopes.back();
    scope[name] = addr;
}

/* 从栈顶往下找, 返回最近声明的 alloca (内层遮蔽外层); 找不到返回 nullptr. */
Value* lookup(SymbolTable& st, const string& name) {
    for (int i = static_cast<int>(st.scopes.size()) - 1; i >= 0; --i) {
        map<string, Value*>& scope = st.scopes[i];
        auto it = scope.find(name);
        if (it != scope.end()) {
            return it->second;
        }
    }
    return nullptr;
}

// ---------------------------------------------------------------- 上下文

/* 一层循环: continue 跳 head, break 跳 exit. */
struct LoopContext {
    BasicBlock* head;
    BasicBlock* exit;
};

/* IR 生成的全部状态. b.func 是当前函数, b.block 是当前块. */
struct CodegenContext {
    Module* module = nullptr;
    IRBuilder b;
    SymbolTable symbol_table;
    vector<LoopContext> loop_stack;
};

// ---------------------------------------------------------------- 基本块排布

/* 建一个基本块但先不放进函数. 等生成代码真正走进它时再由 enter_block 追加到末尾,
   这样块的排列顺序就是源码顺序, 后端可以省掉很多跳到下一块的 j. */
BasicBlock* make_block(Function* f, const string& hint) {
    BasicBlock* bb = add_block(f, hint);
    f->blocks.pop_back();
    return bb;
}

/* 把 bb 追加到当前函数末尾, 并设为当前块. */
void enter_block(CodegenContext& ctx, BasicBlock* bb) {
    ctx.b.func->blocks.push_back(bb);
    ctx.b.setBlock(bb);
}

// ---------------------------------------------------------------- 常量折叠

/* 32 位补码回绕: 先截到低 32 位, 再按有符号解释. */
int wrap32(long long v) {
    uint32_t low = static_cast<uint32_t>(v);
    return static_cast<int>(low);
}

/* 两个常量的算术运算能否在编译期算出. 除零与 INT_MIN / -1 留到运行期. */
bool can_fold(Opcode op, int lhs, int rhs) {
    if (op != Opcode::SDIV && op != Opcode::SREM) {
        return true;
    }
    if (rhs == 0) {
        return false;
    }
    if (lhs == INT32_MIN && rhs == -1) {
        return false;
    }
    return true;
}

/* 编译期计算 lhs op rhs, 调用前已用 can_fold 检查过. 加减乘按 64 位算再回绕. */
int fold_arith(Opcode op, int lhs, int rhs) {
    long long a = lhs;
    long long b = rhs;
    switch (op) {
        case Opcode::ADD: return wrap32(a + b);
        case Opcode::SUB: return wrap32(a - b);
        case Opcode::MUL: return wrap32(a * b);
        case Opcode::SDIV: return lhs / rhs;
        case Opcode::SREM: return lhs % rhs;
        default: return 0;
    }
}

// ---------------------------------------------------------------- 表达式 (算法 5, 6)

Value* emit_expression(CodegenContext& ctx, Expression* e);

/* 5.1 一元运算: + 不变; - 是 sub 0, v; ! 是 zext(icmp eq v, 0). 操作数是常量时直接折叠. */
Value* emit_unary(CodegenContext& ctx, UnaryOp op, Value* v) {
    bool is_const = (v->kind == ValueKind::CONST);

    if (op == UnaryOp::PLUS) {
        return v;
    }

    if (op == UnaryOp::MINUS) {
        if (is_const) {
            return const_i32(wrap32(-static_cast<long long>(v->const_val)));
        }
        return ctx.b.binary(Opcode::SUB, const_i32(0), v);
    }

    // 走到这里是逻辑非.
    if (is_const) {
        return const_i32(v->const_val == 0 ? 1 : 0);
    }
    Value* cmp = ctx.b.icmp(ICmpPred::EQ, v, const_i32(0));
    return ctx.b.zext(cmp);
}

/* 关系运算符 -> icmp 谓词. 只对 LT GT LE GE EQ NE 调用. */
ICmpPred relation_pred(BinaryOp op) {
    switch (op) {
        case BinaryOp::LT: return ICmpPred::SLT;
        case BinaryOp::GT: return ICmpPred::SGT;
        case BinaryOp::LE: return ICmpPred::SLE;
        case BinaryOp::GE: return ICmpPred::SGE;
        case BinaryOp::EQ: return ICmpPred::EQ;
        default: return ICmpPred::NE;
    }
}

/* 是不是 < > <= >= == != 中的一个. */
bool is_relation(BinaryOp op) {
    switch (op) {
        case BinaryOp::LT:
        case BinaryOp::GT:
        case BinaryOp::LE:
        case BinaryOp::GE:
        case BinaryOp::EQ:
        case BinaryOp::NE: return true;
        default: return false;
    }
}

/* 两个常量按 icmp 谓词比较, 结果是 0 或 1. */
int fold_relation(ICmpPred pred, int lhs, int rhs) {
    bool result = false;
    switch (pred) {
        case ICmpPred::EQ: result = (lhs == rhs); break;
        case ICmpPred::NE: result = (lhs != rhs); break;
        case ICmpPred::SLT: result = (lhs < rhs); break;
        case ICmpPred::SGT: result = (lhs > rhs); break;
        case ICmpPred::SLE: result = (lhs <= rhs); break;
        case ICmpPred::SGE: result = (lhs >= rhs); break;
    }
    return result ? 1 : 0;
}

/*  算法 6: 条件求值

    输入:
      · e: 条件表达式, 结果按 "非 0 为真" 解释.
      · true_bb, false_bb: 为真 / 为假时的跳转目标.
    过程:
      · && : lhs 为假直接去 false_bb, 为真才进 and.rhs 块再看 rhs; || 对称.
      · ! : 交换两个目标后递归, 不生成任何指令.
      · 关系运算: icmp 后直接 br, 不经过 zext.
      · 常量: 直接 br 到对应目标.
      · 其余: 求出 i32 值后与 0 比较.
    输出: 无返回值. 出口时当前块已经以 br 结尾. */
void emit_cond(CodegenContext& ctx, Expression* e, BasicBlock* true_bb, BasicBlock* false_bb) {
    IRBuilder& b = ctx.b;

    if (e->kind == ExpKind::BINARY && e->binary_op == BinaryOp::AND) {
        // lhs 为真才需要看 rhs.
        BasicBlock* rhs_bb = make_block(b.func, "and.rhs");
        emit_cond(ctx, e->lhs, rhs_bb, false_bb);
        enter_block(ctx, rhs_bb);
        emit_cond(ctx, e->rhs, true_bb, false_bb);
        return;
    }

    if (e->kind == ExpKind::BINARY && e->binary_op == BinaryOp::OR) {
        // lhs 为假才需要看 rhs.
        BasicBlock* rhs_bb = make_block(b.func, "or.rhs");
        emit_cond(ctx, e->lhs, true_bb, rhs_bb);
        enter_block(ctx, rhs_bb);
        emit_cond(ctx, e->rhs, true_bb, false_bb);
        return;
    }

    if (e->kind == ExpKind::UNARY && e->unary_op == UnaryOp::NOT) {
        emit_cond(ctx, e->lhs, false_bb, true_bb);
        return;
    }

    if (e->kind == ExpKind::BINARY && is_relation(e->binary_op)) {
        Value* lhs = emit_expression(ctx, e->lhs);
        Value* rhs = emit_expression(ctx, e->rhs);
        ICmpPred pred = relation_pred(e->binary_op);

        // 两边都是常量, 编译期就知道往哪跳.
        if (lhs->kind == ValueKind::CONST && rhs->kind == ValueKind::CONST) {
            int lhs_value = static_cast<int>(lhs->const_val);
            int rhs_value = static_cast<int>(rhs->const_val);
            int taken = fold_relation(pred, lhs_value, rhs_value);
            b.br(taken != 0 ? true_bb : false_bb);
            return;
        }

        Value* cmp = b.icmp(pred, lhs, rhs);
        b.condBr(cmp, true_bb, false_bb);
        return;
    }

    // 其余表达式: 先求值, 再看是否非 0.
    Value* v = emit_expression(ctx, e);
    if (v->kind == ValueKind::CONST) {
        b.br(v->const_val != 0 ? true_bb : false_bb);
        return;
    }
    Value* cmp = b.icmp(ICmpPred::NE, v, const_i32(0));
    b.condBr(cmp, true_bb, false_bb);
}

/*  5.4: && 与 || 当值用. 借 emit_cond 跳到两个块, 分别往一个临时 alloca 存 1 和 0,
    在 merge 块 load 出来. 不用 phi, 保持第三部分只有 alloca / load / store. */
Value* emit_logic(CodegenContext& ctx, Expression* e) {
    IRBuilder& b = ctx.b;

    Value* slot = b.createEntryAlloca("bool");
    BasicBlock* true_bb = make_block(b.func, "bool.true");
    BasicBlock* false_bb = make_block(b.func, "bool.false");
    BasicBlock* merge_bb = make_block(b.func, "bool.end");

    emit_cond(ctx, e, true_bb, false_bb);

    enter_block(ctx, true_bb);
    b.store(const_i32(1), slot);
    b.br(merge_bb);

    enter_block(ctx, false_bb);
    b.store(const_i32(0), slot);
    b.br(merge_bb);

    enter_block(ctx, merge_bb);
    return b.load(slot);
}

/* 二元运算符 -> 算术 Opcode. 只对 ADD SUB MUL DIV MOD 调用. */
Opcode arith_opcode(BinaryOp op) {
    switch (op) {
        case BinaryOp::ADD: return Opcode::ADD;
        case BinaryOp::SUB: return Opcode::SUB;
        case BinaryOp::MUL: return Opcode::MUL;
        case BinaryOp::DIV: return Opcode::SDIV;
        default: return Opcode::SREM;
    }
}

/* 二元运算: 逻辑运算转给 emit_logic, 关系运算 icmp + zext, 算术运算直接一条指令.
   左右操作数从左到右求值; 两边都是常量时折叠. */
Value* emit_binary(CodegenContext& ctx, Expression* e) {
    IRBuilder& b = ctx.b;

    if (e->binary_op == BinaryOp::AND || e->binary_op == BinaryOp::OR) {
        return emit_logic(ctx, e);
    }

    Value* lhs = emit_expression(ctx, e->lhs);
    Value* rhs = emit_expression(ctx, e->rhs);
    bool both_const = (lhs->kind == ValueKind::CONST && rhs->kind == ValueKind::CONST);

    if (is_relation(e->binary_op)) {
        ICmpPred pred = relation_pred(e->binary_op);
        if (both_const) {
            int lhs_value = static_cast<int>(lhs->const_val);
            int rhs_value = static_cast<int>(rhs->const_val);
            return const_i32(fold_relation(pred, lhs_value, rhs_value));
        }
        Value* cmp = b.icmp(pred, lhs, rhs);
        return b.zext(cmp);
    }

    Opcode op = arith_opcode(e->binary_op);
    if (both_const) {
        int lhs_value = static_cast<int>(lhs->const_val);
        int rhs_value = static_cast<int>(rhs->const_val);
        if (can_fold(op, lhs_value, rhs_value)) {
            return const_i32(fold_arith(op, lhs_value, rhs_value));
        }
    }
    return b.binary(op, lhs, rhs);
}

/* 函数调用: 实参从左到右求值后 call. void 函数的结果不会被当值用 (语义保证),
   为防万一仍返回常量 0, 让调用方拿到一个合法的 i32. */
Value* emit_call(CodegenContext& ctx, Expression* e) {
    vector<Value*> args;
    for (Expression* arg : e->args) {
        Value* v = emit_expression(ctx, arg);
        args.push_back(v);
    }

    Function* callee = find_function(ctx.module, e->name);
    if (callee == nullptr) {
        // 调用了不存在的函数, 语义分析本该拦下; 这里只保证 IR 合法.
        return const_i32(0);
    }

    Value* result = ctx.b.call(callee, args);
    if (callee->ret_type == IRType::VOID) {
        return const_i32(0);
    }
    return result;
}

/* 算法 5: 返回表达式的 i32 结果. 结果可能是常量 (CONST), 调用方要能处理. */
Value* emit_expression(CodegenContext& ctx, Expression* e) {
    switch (e->kind) {
        case ExpKind::NUMBER: {
            return const_i32(wrap32(e->value));
        }
        case ExpKind::VARIABLE: {
            Value* addr = lookup(ctx.symbol_table, e->name);
            if (addr == nullptr) {
                // 未声明的变量, 语义分析本该拦下; 这里按 0 处理.
                return const_i32(0);
            }
            return ctx.b.load(addr, e->name);
        }
        case ExpKind::UNARY: {
            Value* v = emit_expression(ctx, e->lhs);
            return emit_unary(ctx, e->unary_op, v);
        }
        case ExpKind::BINARY: {
            return emit_binary(ctx, e);
        }
        case ExpKind::CALL: {
            return emit_call(ctx, e);
        }
    }
    return const_i32(0);
}

// ---------------------------------------------------------------- 语句 (算法 4, 7, 8, 6.3)

void emit_statement(CodegenContext& ctx, Statement* s);

/* 依次生成块内语句. 当前块一旦终结 (return / break / continue 之后),
   本层剩下的语句都不可达, 直接跳过. 作用域由调用方开关. */
void emit_stmts(CodegenContext& ctx, const vector<Statement*>& stmts) {
    for (Statement* s : stmts) {
        if (ctx.b.terminated()) {
            return;
        }
        emit_statement(ctx, s);
    }
}

/*  算法 7: if 语句

    输入: s 为 IF 语句, 当前块未终结.
    过程:
      · 条件用 emit_cond 直接跳到 then 或 else (无 else 时是 end.if).
      · 每个分支生成完后若没终结, 补一条 br end.if.
      · 两个分支都终结时 end.if 没有前驱, 不放进函数, 当前块保持终结状态,
        让后面的语句被 emit_stmts 当成不可达跳过.
    输出: 无返回值. 出口时当前块是 end.if, 或者是已终结的分支块. */
void emit_if(CodegenContext& ctx, Statement* s) {
    IRBuilder& b = ctx.b;
    Function* f = b.func;

    BasicBlock* then_bb = make_block(f, "then");
    BasicBlock* else_bb = nullptr;
    if (s->else_stmt != nullptr) {
        else_bb = make_block(f, "else");
    }
    BasicBlock* end_bb = make_block(f, "end.if");

    // 无 else 时, 条件为假直接去 end.if.
    BasicBlock* false_bb = (else_bb != nullptr) ? else_bb : end_bb;
    emit_cond(ctx, s->cond, then_bb, false_bb);

    // then 分支.
    enter_block(ctx, then_bb);
    emit_statement(ctx, s->then_stmt);
    bool reaches_end = false;
    if (!b.terminated()) {
        b.br(end_bb);
        reaches_end = true;
    }

    // else 分支.
    if (else_bb != nullptr) {
        enter_block(ctx, else_bb);
        emit_statement(ctx, s->else_stmt);
        if (!b.terminated()) {
            b.br(end_bb);
            reaches_end = true;
        }
    } else {
        reaches_end = true;
    }

    if (!reaches_end) {
        // 两个分支都 return / break / continue 了, end.if 没有前驱, 不放进函数.
        return;
    }
    enter_block(ctx, end_bb);
}

/*  算法 8: while 语句

    输入: s 为 WHILE 语句, 当前块未终结.
    过程:
      · 当前块 br 到 while.cond; cond 块里用 emit_cond 跳 while.body 或 while.exit.
      · 生成循环体前把 (cond, exit) 压进 loop_stack, 供 continue / break 使用.
      · 循环体结束时若没终结, 补 br while.cond 形成回边.
    输出: 无返回值. 出口时当前块是 while.exit. */
void emit_while(CodegenContext& ctx, Statement* s) {
    IRBuilder& b = ctx.b;
    Function* f = b.func;

    BasicBlock* cond_bb = make_block(f, "while.cond");
    BasicBlock* body_bb = make_block(f, "while.body");
    BasicBlock* exit_bb = make_block(f, "while.exit");

    b.br(cond_bb);
    enter_block(ctx, cond_bb);
    emit_cond(ctx, s->cond, body_bb, exit_bb);

    enter_block(ctx, body_bb);
    ctx.loop_stack.push_back({cond_bb, exit_bb});
    emit_statement(ctx, s->body);
    ctx.loop_stack.pop_back();
    if (!b.terminated()) {
        b.br(cond_bb);
    }

    enter_block(ctx, exit_bb);
}

/* 声明语句: 在入口块开头建 alloca, 有初值就 store. 初值在登记名字之前求值,
   所以 int a = a; 里右边的 a 指外层的 a. 没有初值时存 0, 让结果可复现. */
void emit_decl(CodegenContext& ctx, Statement* s) {
    IRBuilder& b = ctx.b;

    Value* init = nullptr;
    if (s->expr != nullptr) {
        init = emit_expression(ctx, s->expr);
    } else {
        init = const_i32(0);
    }

    Value* addr = b.createEntryAlloca(s->name);
    b.store(init, addr);
    declare(ctx.symbol_table, s->name, addr);
}

/* 算法 4: 按语句种类分派. 调用前当前块未终结. */
void emit_statement(CodegenContext& ctx, Statement* s) {
    IRBuilder& b = ctx.b;

    switch (s->kind) {
        case StatementKind::BLOCK: {
            push_scope(ctx.symbol_table);
            emit_stmts(ctx, s->stmts);
            pop_scope(ctx.symbol_table);
            break;
        }
        case StatementKind::EMPTY: {
            break;
        }
        case StatementKind::EXPR: {
            emit_expression(ctx, s->expr);
            break;
        }
        case StatementKind::ASSIGN: {
            Value* v = emit_expression(ctx, s->expr);
            Value* addr = lookup(ctx.symbol_table, s->name);
            if (addr != nullptr) {
                b.store(v, addr);
            }
            break;
        }
        case StatementKind::DECL: {
            emit_decl(ctx, s);
            break;
        }
        case StatementKind::IF: {
            emit_if(ctx, s);
            break;
        }
        case StatementKind::WHILE: {
            emit_while(ctx, s);
            break;
        }
        case StatementKind::BREAK: {
            if (!ctx.loop_stack.empty()) {
                b.br(ctx.loop_stack.back().exit);
            }
            break;
        }
        case StatementKind::CONTINUE: {
            if (!ctx.loop_stack.empty()) {
                b.br(ctx.loop_stack.back().head);
            }
            break;
        }
        case StatementKind::RETURN: {
            // void 函数里 return 带了表达式时, 仍然求值但丢掉结果.
            Value* v = nullptr;
            if (s->expr != nullptr) {
                v = emit_expression(ctx, s->expr);
            }
            if (b.func->ret_type == IRType::VOID) {
                b.ret(nullptr);
            } else if (v == nullptr) {
                b.ret(const_i32(0));
            } else {
                b.ret(v);
            }
            break;
        }
    }
}

// ---------------------------------------------------------------- 函数与程序 (算法 2, 3)

/* 第七节: 运行时库 libtoyc.a 提供的两个外部函数. */
void declare_externals(Module* m) {
    add_function(m, "getint", IRType::I32, {}, true);
    add_function(m, "putint", IRType::VOID, {"x"}, true);
}

/* 先为所有用户函数建好签名, 函数体之后再填. 这样调用在定义之前的函数也能找到. */
void declare_functions(Module* m, Unit* unit) {
    for (Func* func : unit->funcs) {
        IRType ret_type = (func->return_type == Type::VOID) ? IRType::VOID : IRType::I32;

        vector<string> param_names;
        for (const Parameter& p : func->params) {
            param_names.push_back(p.name + ".arg");
        }

        add_function(m, func->name, ret_type, param_names, false);
    }
}

/*  算法 3: 生成一个函数

    输入: func 为 AST 里的函数, 签名已由 declare_functions 建好.
    过程:
      · 建入口块, 开最外层作用域.
      · 每个形参 alloca 一个同名变量, 把 ARG store 进去并登记名字.
      · 函数体的语句直接放在最外层作用域 (与形参共用), 不再额外开一层.
      · 末尾没有终结指令时补 ret: void 补 ret void, int 补 ret i32 0.
    输出: 无返回值, 函数体填进 IR. */
void emit_function(CodegenContext& ctx, Func* func) {
    Function* f = find_function(ctx.module, func->name);
    if (f == nullptr || !f->blocks.empty()) {
        // 同名函数重复定义, 语义分析本该拦下; 只生成第一个.
        return;
    }

    IRBuilder& b = ctx.b;
    b.func = f;
    enter_block(ctx, make_block(f, "entry"));
    ctx.symbol_table.scopes.clear();
    ctx.loop_stack.clear();
    push_scope(ctx.symbol_table);

    // 形参落到栈上, 之后和普通局部变量一样 load / store.
    for (size_t i = 0; i < func->params.size(); ++i) {
        const string& name = func->params[i].name;
        Value* addr = b.createEntryAlloca(name);
        b.store(f->args[i], addr);
        declare(ctx.symbol_table, name, addr);
    }

    emit_stmts(ctx, func->body->stmts);

    if (!b.terminated()) {
        if (f->ret_type == IRType::VOID) {
            b.ret(nullptr);
        } else {
            b.ret(const_i32(0));
        }
    }

    pop_scope(ctx.symbol_table);
}

/* 算法 2: 整个程序. 先 declare 外部函数与全部用户函数签名, 再逐个生成函数体. */
Module* generate_ir(Unit* unit) {
    CodegenContext ctx;
    ctx.module = new_module();
    ctx.b.module = ctx.module;

    declare_externals(ctx.module);
    declare_functions(ctx.module, unit);

    for (Func* f : unit->funcs) {
        emit_function(ctx, f);
    }
    return ctx.module;
}

// 第三部分 · AST -> LLVM IR. 函数名和网页第三部分的算法一一对应, 函数体待实现.
#include "headers/irgen.h"
#include "headers/ir_builder.h"
#include "headers/todo.h"
using namespace std;

// ---------------------------------------------------------------- 算法 1: 作用域栈

// 每层: 变量名 -> 它的 alloca
struct SymbolTable {
    vector<map<string,Value*>> scopes;
};

void pushScope(SymbolTable& st){
    (void)st;
    TODO("pushScope");
}

void popScope(SymbolTable& st){
    (void)st;
    TODO("popScope");
}

void declare(SymbolTable& st,string name,Value* addr){
    (void)st;(void)name;(void)addr;
    TODO("declare");
}

// 从栈顶往下找, 找到最近声明的那个 (内层遮蔽外层)
Value* lookup(SymbolTable& st,string name){
    (void)st;(void)name;
    TODO("lookup");
}

// ---------------------------------------------------------------- 上下文

struct LoopContext {BasicBlock* head;BasicBlock* exit;};

struct CodegenContext {
    Module* module = nullptr;
    IRBuilder b;                     // b.func 是当前函数, b.block 是当前块
    SymbolTable symbol_table;
    vector<LoopContext> loop_stack;
};

// ---------------------------------------------------------------- 表达式 (算法 5, 6)

Value* emitExpression(CodegenContext& ctx,Expression* e);

// 5.1: + 不变; - 是 sub 0, v; ! 是 zext(icmp eq v, 0)
Value* emitUnary(CodegenContext& ctx,UnaryOp op,Value* v){
    (void)ctx;(void)op;(void)v;
    TODO("emitUnary");
}

// 算法 6: 条件求值并跳到 true_bb / false_bb, && || 在这里短路
void emitCond(CodegenContext& ctx,Expression* e,BasicBlock* true_bb,BasicBlock* false_bb){
    (void)ctx;(void)e;(void)true_bb;(void)false_bb;
    TODO("emitCond");
}

// 5.4: && || 当值用时, 用 emitCond 跳到两个块分别 store 1 / 0, 再在 merge 块 load
Value* emitBooleanValue(CodegenContext& ctx,Expression* e){
    (void)ctx;(void)e;
    TODO("emitBooleanValue");
}

// 算法 5: 返回表达式的 i32 结果
Value* emitExpression(CodegenContext& ctx,Expression* e){
    (void)ctx;(void)e;
    TODO("emitExpression");
}

// ---------------------------------------------------------------- 语句 (算法 4, 7, 8, 6.3)

void emitStatement(CodegenContext& ctx,Statement* s){
    (void)ctx;(void)s;
    TODO("emitStatement");
}

// ---------------------------------------------------------------- 函数与程序 (算法 2, 3)
    
// 第七节: declare i32 @getint() / declare void @putint(i32)
void declareExternalFunctions(Module* m){
    (void)m;
    TODO("declareExternalFunctions");
}

// 算法 3: 入口块、形参 alloca + store、函数体 (与形参共用最外层作用域)、补 ret
void emitFunction(CodegenContext& ctx,Func* func){
    (void)ctx;(void)func;
    TODO("emitFunction");
}

// 算法 2
Module* generate_ir(Unit* unit){
    CodegenContext ctx;
    ctx.module = new_module();
    ctx.b.module = ctx.module;
    declareExternalFunctions(ctx.module);
    for(Func* f:unit->funcs) emitFunction(ctx,f);
    return ctx.module;
}

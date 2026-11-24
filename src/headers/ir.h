// 接口 ③: IR 数据结构. IR 生成 / 优化 / 后端三方共用.
//
// 我们的 IR 就是 LLVM IR 的一个子集 (见网页第三部分), 数据结构自己写, 不依赖 LLVM 库.
// print_module 打印出来的文本是合法的 .ll, 可以拿 clang / opt / lli 检查.
//
// 结构和 LLVM 一样:  Module -> Function -> BasicBlock -> 指令
//
// 设计约定 (和 ast.h 一样, 不用继承、虚函数和模板):
//   * LLVM 里的 Instruction / Argument / ConstantInt 在这里都是一个 Value, 用 kind 区分.
//     指令的各个字段只用到一部分, 见 Opcode 的注释.
//   * 所有对象都用 new 创建、用裸指针连接, 编译期间不释放.
//   * 每个 Value 记录"谁用了我" (users), 改操作数一律用 set_operand / add_operand,
//     不要直接改 ops, 否则 users 会对不上 (mem2reg、DCE 都靠 users).
//   * 第三部分只生成 alloca / load / store 形式; phi 由第五部分的 mem2reg、内联、
//     尾递归转循环、派生归纳变量与循环版本化产生.
//
// 必须保持的规则 (verify_module 会检查):
//   1. 每个基本块非空, 最后一条是终结指令 (br / ret), 中间不能有终结指令;
//   2. phi 只能出现在基本块开头;
//   3. 所有 alloca 都在入口块开头 (由 IRBuilder::createEntryAlloca 保证);
//   4. 同一个函数里所有名字 (值和基本块共用) 不重复, 由 unique_name 保证.
#pragma once

#include <map>
#include <ostream>
#include <string>
#include <vector>
using namespace std;

struct BasicBlock;
struct Function;

enum class IRType {
    VOID,
    I1,     // icmp 的结果, 只用于 br 的条件和 zext
    I32,    // ToyC 的 int
    I64,    // 强度削减临时使用的 64 位中间值, 只由 sext / trunc 与 i32 互通
    PTR,    // alloca 的结果 (指向一个 i32)
};

enum class ValueKind {
    CONST,  // 整数常量, 用到: type, const_val
    ARG,    // 函数形参, 用到: type, name, parent_func
    INST,   // 指令,     用到: 下面 Opcode 注释里写的字段
};

// 每种指令用到的字段. "%r" 表示指令自己 (有结果的指令才有名字).
enum class Opcode {
    ADD, SUB, MUL, SDIV, SREM,  // %r = add i32 ops[0], ops[1]               type = I32 / I64
    AND, OR, XOR,               // %r = and i32 ops[0], ops[1]               type = I32 / I64
    SHL, LSHR, ASHR,            // %r = shl i32 ops[0], ops[1]               type = I32 / I64
    ICMP,                       // %r = icmp pred i32 ops[0], ops[1]         type = I1
    ZEXT,                       // %r = zext i1 ops[0] to i32                type = I32
    SEXT,                       // %r = sext i32 ops[0] to i64               type = I64
    TRUNC,                      // %r = trunc i64 ops[0] to i32              type = I32
    ALLOCA,                     // %r = alloca i32                           type = PTR
    LOAD,                       // %r = load i32, ptr ops[0]                 type = I32
    STORE,                      // store i32 ops[0], ptr ops[1]              type = VOID
    BR,                         // br label blocks[0]                        type = VOID
    CONDBR,                     // br i1 ops[0], label blocks[0], blocks[1]   (真, 假)
    RET,                        // ret void  /  ret i32 ops[0]               type = VOID
    CALL,                       // [%r =] call 返回类型 @callee(i32 ops[0], ...)  type = callee 返回类型
    PHI,                        // %r = phi i32 [ops[0], blocks[0]], [ops[1], blocks[1]], ...
};

enum class ICmpPred { EQ, NE, SLT, SGT, SLE, SGE };

struct Value {
    ValueKind kind = ValueKind::INST;
    IRType type = IRType::I32;
    string name;                  // 不带 %. CONST 没有名字; 没有结果的指令 (store/br/ret/void call) 也没有

    vector<Value*> users;         // 用到我的指令, 一次使用记一次 (同一条指令用两次就出现两次)

    // CONST: i32 常量保持在 int 范围; i64 常量用于乘魔数等中间值.
    long long const_val = 0;

    // ARG
    Function* parent_func = nullptr;

    // INST
    Opcode op = Opcode::ADD;
    ICmpPred pred = ICmpPred::EQ;      // ICMP
    vector<Value*> ops;                // 操作数, 含义见 Opcode
    vector<BasicBlock*> blocks;        // BR / CONDBR: 跳转目标;  PHI: 每个 ops[i] 来自 blocks[i]
    Function* callee = nullptr;        // CALL
    BasicBlock* parent = nullptr;      // 所在基本块
};

struct BasicBlock {
    string name;                  // 标签名, 不带 %
    vector<Value*> insts;         // 按顺序; 最后一条是终结指令
    Function* parent = nullptr;
};

struct Function {
    string name;                  // 不带 @
    IRType ret_type = IRType::I32;    // I32 或 VOID
    vector<Value*> args;          // kind == ARG, 类型都是 I32
    vector<BasicBlock*> blocks;   // blocks[0] 是入口块
    bool is_declare = false;      // getint / putint 这种外部函数: 只有 declare, 没有 blocks

    map<string, int> used_names;  // unique_name 用的, 别直接改
    int tmp_count = 0;
};

struct Module {
    string target_triple = "riscv64-unknown-elf";
    vector<Function*> funcs;      // 先放 declare 的外部函数, 再按源码顺序放定义
};

// ---------------------------------------------------------------- 创建

// 建一个空模块. irgen 的 generate_ir 开头调用.
Module* new_module();
// 在 m 里加一个函数. param_names 是形参名 (会成为 ARG 的名字); is_declare 为 true 表示外部函数.
Function* add_function(Module* m, string name, IRType ret_type, vector<string> param_names, bool is_declare);
Function* find_function(Module* m, string name);   // 找不到返回 nullptr

// 在 f 末尾加一个基本块, name 是名字提示 (如 "while_cond"), 实际名字由 unique_name 决定.
BasicBlock* add_block(Function* f, string name);

Value* const_i32(int v);          // 每次都新建一个常量, 不做唯一化
Value* const_i64(long long v);

// 函数内取一个没用过的名字: hint 为空时得到 t0, t1, ...; 否则 hint, hint.1, hint.2, ...
string unique_name(Function* f, string hint);

// ---------------------------------------------------------------- 修改 (自动维护 users)

void add_operand(Value* inst, Value* v);
void remove_user(Value* v, Value* inst);   // 从 v 的 users 里去掉一次 inst
void set_operand(Value* inst, int i, Value* v);
// 把所有用到 from 的地方换成 to (mem2reg 用 load 的结果换成存进去的值, 就靠它)
void replace_uses(Value* from, Value* to);
// 把指令从所在基本块删掉, 并从它操作数的 users 里去掉自己. 调用前应保证没人再用它.
void erase_inst(Value* inst);

bool is_terminator(Value* inst);  // BR / CONDBR / RET
Value* terminator(BasicBlock* bb);              // 最后一条是终结指令就返回它, 否则 nullptr
vector<BasicBlock*> successors(BasicBlock* bb); // 由终结指令决定
vector<BasicBlock*> predecessors(BasicBlock* bb); // 扫描整个函数得到, 有重复跳转时只算一次

// ---------------------------------------------------------------- 输出与检查

// -ir 的输出: 整个模块的 LLVM IR 文本.
void print_module(Module* m, ostream& out);
// 检查上面 4 条规则, 不满足就往 err 写原因并返回 false. 每个 pass 之后都可以调一次.
bool verify_module(Module* m, ostream& err);

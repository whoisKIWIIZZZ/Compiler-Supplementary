/*  接口 ③: IR 数据结构. 由 ToyC 的 LLVM 风格 IR 改造而来.

    结构是 Module -> Function -> BasicBlock -> 指令, 指令是 SSA 形式.
    与 ToyC 的 IR 相比有三处不同:
      · 值的类型增加了浮点数、张量、下标张量, 张量带静态形状.
      · 矩阵乘、内建算子、层调用各有自己的操作码.
      · 条件跳转记录它的汇合块 merge, 循环头记录出口块 follow, 做法取自 SPIR-V.
        有了这两个标记, 优化后的 CFG 仍能直接还原成 Python 的 if 与 while.

    必须保持的规则 (verify_module 会检查):
      1. 每个基本块非空, 最后一条是终结指令, 中间不能有终结指令;
      2. phi 只能出现在基本块开头, 入边与前驱一一对应;
      3. 所有 alloca 都在入口块开头;
      4. 改操作数一律用 set_operand / add_operand, 保证 users 正确. */
#pragma once

#include <map>
#include <ostream>
#include <string>
#include <vector>

#include "builtins.h"
#include "diagnostics.h"
#include "poly.h"
using namespace std;

struct BasicBlock;
struct Function;
struct LayerInfo;
struct InstanceInfo;

enum class IRType { VOID, INT, FLOAT, TENSOR, INDEX, TEXT, PTR };

enum class ValueKind {
    CONST,    // 整数 / 浮点 / 字符串常量
    UNKNOWN,  // 类型标注里的 ?, 只作 ASSERT 的操作数
    UNDEF,    // 变量在这条路径上还没有定义, 只作 phi 的操作数
    ARG,      // 函数形参
    INST,     // 指令
};

// clang-format off
enum class Opcode {
    ADD, SUB, MUL, DIV, MOD,  // 标量运算或带广播的逐元素运算, 由 type 区分
    CMP,                      // %r = cmp pred ops[0], ops[1]            结果为 INT 的 0 / 1
    NOT,                      // %r = not ops[0]
    TOFLOAT,                  // %r = tofloat ops[0]                     INT -> FLOAT
    MATMUL,                   // %r = matmul ops[0], ops[1]
    BUILTIN,                  // [%r =] 内建名 ops...                    见 builtin 字段
    CALL,                     // [%r =] call callee(ops...)              调用层时 instance 非空
    WEIGHT,                   // %r = weight 名字                        读取当前层的权重
    DIM,                      // %r = dim 名字                           读取隐式维度变量或层的维度
    ASSERT,                   // %r = assert ops[0] : [ops[1], ...]      形状标注; 证明后会被删掉
    ALLOCA, LOAD, STORE,      // 只在 mem2reg 之前出现
    BR, CONDBR, RET,          // 终结指令
    PHI,                      // %r = phi [ops[i], blocks[i]]...
};

// clang-format on

enum class CmpPred { EQ, NE, LT, GT, LE, GE };

/*  张量形状的抽象值

    构成一个格: 未到达 < 具体形状 (每一维再按 多项式 < ? 排序) < 秩未知.
    quiet 表示它来自一处已经报过的错误, 后续不再为它报警. */
struct Shape {
    bool known = false;  // 秩是否已知
    bool quiet = false;
    vector<Poly> dims;

    bool operator==(const Shape& other) const;
};

/* 写成 [B, 128]; 秩未知写成 [...]. */
string format_shape(const Shape& shape);

struct Value {
    ValueKind kind = ValueKind::INST;
    IRType type = IRType::INT;
    IRType elem = IRType::INT;        // ALLOCA: 变量本身的类型
    string name;                      // 不带 %; 没有结果的指令为空
    string hint;                      // 对应的源码变量名, 自动编号的中间值为空
    SourceLoc loc;
    vector<Value*> users;             // 用到我的指令, 一次使用记一次

    // CONST
    long long number = 0;
    double real = 0;
    string text;                      // 浮点与字符串常量的原文; WEIGHT 与 DIM 的名字

    // INST
    Opcode op = Opcode::ADD;
    CmpPred pred = CmpPred::EQ;
    const Builtin* builtin = nullptr;
    Function* callee = nullptr;
    InstanceInfo* instance = nullptr;
    string purpose;                   // ASSERT: 报错时说明这是哪里的标注
    vector<Value*> ops;
    vector<BasicBlock*> blocks;       // BR / CONDBR: 跳转目标; PHI: 各操作数的来源块
    BasicBlock* merge = nullptr;      // CONDBR: 两个分支的汇合块, 不存在时为空
    BasicBlock* parent = nullptr;

    // 形状分析的结果. reached 为假表示格的底, 即还没有值流到这里.
    bool reached = false;
    Poly poly;                        // INT: 符号值, 未知时为 ?
    Shape shape;                      // TENSOR / INDEX
    bool proved = false;              // ASSERT: 已静态证明
};

struct BasicBlock {
    string name;
    vector<Value*> insts;
    Function* parent = nullptr;
    BasicBlock* follow = nullptr;     // 循环头: 循环结束后去的块. 非循环头为空
    bool loop = false;                // 是否是循环头
};

/* 函数形参或返回值的形状标注, 维度是关于本函数维度变量的多项式. */
struct Signature {
    bool shaped = false;
    vector<Poly> dims;
};

struct Function {
    string name;
    SourceLoc loc;
    IRType ret_type = IRType::VOID;
    Signature ret_shape;
    vector<Value*> args;
    vector<Signature> arg_shapes;     // 与 args 等长
    vector<bool> dim_args;            // 该形参是否是 dim
    vector<string> implicit_dims;     // 由实参形状反推的维度变量
    vector<BasicBlock*> blocks;       // blocks[0] 是入口块
    LayerInfo* layer = nullptr;       // forward 所属的层, 普通函数为空
    bool entry_check = false;         // 有调用点无法静态证明, 需要在入口做运行时检查

    map<string, int> used_names;      // unique_name 用的, 不要直接改
    int name_count = 0;
};

struct WeightInfo {
    string name;
    string init;
    SourceLoc loc;
    vector<Poly> dims;
    string scale;  // 初始化尺度的 Python 表达式, 建层时求值一次, 空串表示用默认值
};

struct InstanceInfo {
    string name;
    LayerInfo* layer = nullptr;
    vector<Poly> args;
    SourceLoc loc;
};

struct LayerInfo {
    string name;
    vector<string> dims;
    vector<WeightInfo> weights;
    vector<InstanceInfo*> instances;
    Function* forward = nullptr;
};

struct Module {
    vector<LayerInfo*> layers;
    vector<InstanceInfo*> instances;  // 顶层实例
    vector<Function*> funcs;          // 含各层的 forward, 按源码顺序
};

// ---------------------------------------------------------------- 创建

BasicBlock* add_block(Function* f, const string& name);

Value* make_number(long long value);
Value* make_real(double value, const string& text);

/* 新建一条还没有挂到块上的指令, 有结果的指令自动分配名字. */
Value* make_inst(Opcode op, IRType type, Function* f, const string& hint);

/* 函数内取一个没用过的名字: hint 为空时得到 t0, t1, ...; 否则 hint, hint_1, ... */
string unique_name(Function* f, const string& hint);

/* 给所有值重新起名: 有 hint 的用变量名, 其余从 t0 开始连续编号. 只影响可读性. */
void renumber_values(Function* f);

// ---------------------------------------------------------------- 修改 (自动维护 users)

void add_operand(Value* inst, Value* v);
void remove_user(Value* v, Value* inst);
void set_operand(Value* inst, int i, Value* v);
/* 把所有用到 from 的地方换成 to. from 对应源码变量而 to 没有名字时, 变量名转给 to. */
void replace_uses(Value* from, Value* to);
/* 把指令从所在基本块删掉. 调用前应保证没人再用它. */
void erase_inst(Value* inst);

bool is_terminator(const Value* inst);
Value* terminator(const BasicBlock* bb);
vector<BasicBlock*> successors(const BasicBlock* bb);
vector<BasicBlock*> predecessors(const BasicBlock* bb);

/* 结果只依赖操作数, 没有副作用. */
bool is_pure(const Value* x);
bool has_result(const Value* x);

// ---------------------------------------------------------------- 输出与检查

string format_value(const Value* v);
void print_module(const Module* m, ostream& out);
/* 检查文件头的规则, 不满足就往 err 写原因并返回 false. 每个 pass 之后都可以调一次. */
bool verify_module(const Module* m, ostream& err);

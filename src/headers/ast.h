/*
    对应文法:
      Unit      -> (Import | [pub] (Const | Layer | Instance | Func))*
      Const     -> 'const' ('int'|'float') ID '=' Expr ';'
      Layer     -> 'layer' ID '(' [DimParam (',' DimParam)*] ')' '{' Member* '}'
      DimParam  -> 'dim' ID
      Member    -> 'param' Type ID ['=' ID] ';' | Instance | Func
      Instance  -> [ID ::] ID ID '(' [Expr (',' Expr)*] ')' ';'
      Func      -> Type ID '(' [Param (',' Param)*] ')' Block
      Param     -> (Type | 'dim') ID
      Type      -> 'void' | 'int' | 'float' | ('Tensor'|'Index') [Shape]
      Shape     -> '[' [Dim (',' Dim)*] ']'
      Dim       -> '?' | Expr
      Stmt      -> Block | ';' | Expr ';' | ID '=' Expr ';' | ['const'] Type ID '=' Expr ';'
                 | 'if' '(' Expr ')' Stmt ['else' Stmt] | 'while' '(' Expr ')' Stmt
                 | 'break' ';' | 'continue' ';' | 'return' [Expr] ';'
      Expr      -> 逻辑或 / 逻辑与 / 关系 / 加减 / 乘除模与 '@' / 一元 (+ - !) / 基本表达式
      Primary   -> INT | FLOAT | STRING | ID | ID '(' [Expr (',' Expr)*] ')' | '(' Expr ')' | Shape

    设计约定:
    1. 表达式与语句各只有一种结构体, 用 kind 字段区分种类, 使用方用 switch 分派.
    2. 节点用裸指针相互连接, 编译期间一直存在, 不需要释放.
    3. 括号与分号不进 AST, 但每个节点都记 loc 供报错使用.
    4. 变量声明必须带初值, 这样后续分析不需要处理未初始化的读.
*/
#pragma once

#include <ostream>
#include <set>
#include <string>
#include <vector>

#include "builtins.h"
#include "diagnostics.h"
using namespace std;

/* 值的类型. 形状不属于这里的类型, 由后面的形状分析单独处理. */
enum class Type {
    VOID,
    INT,
    FLOAT,
    TENSOR,  // 浮点张量
    INDEX,   // 整数下标张量, 如标签
    DIM,     // 只用于形参: 编译期维度, 在函数体里当 int 用
    STRING,  // 只用于 print 的实参
    SHAPE,   // 只用于内建函数的形状实参
    ERROR,   // 已经报过错, 抑制连锁诊断
};

enum class UnaryOp { PLUS, MINUS, NOT };

// clang-format off
enum class BinaryOp {
    ADD, SUB, MUL, DIV, MOD, MATMUL,  // + - * / % @
    LT, GT, LE, GE, EQ, NE,           // 关系, 结果为 int 的 0 或 1
    AND, OR,                          // 逻辑, 短路求值
};
// clang-format on

/* 表达式节点的种类. loc 取哪个 Token 见每个取值后面的注释. */
enum class ExpKind {
    NUMBER,    // 整数常量. loc 取常量 Token
    REAL,      // 浮点常量
    TEXT,      // 字符串常量
    VARIABLE,  // 变量引用. loc 取名字 Token
    UNARY,     // 一元运算 op lhs. loc 取运算符 Token
    BINARY,    // 二元运算 lhs op rhs. loc 取运算符 Token
    CALL,      // 调用 name(args), 可以是内建函数、用户函数或层实例. loc 取名字 Token
    SHAPE,     // 形状列表 [args]. loc 取左方括号
    UNKNOWN,   // 未知维度 ?, 只出现在类型标注里
};

/* 表达式节点. kind 决定下面哪些字段有效. */
struct Expression {
    ExpKind kind = ExpKind::NUMBER;
    SourceLoc loc;

    long long value = 0;                // NUMBER
    double real = 0;                    // REAL
    string name;                        // VARIABLE / CALL: 名字; TEXT: 含引号的原文
    UnaryOp unary_op = UnaryOp::PLUS;   // UNARY
    BinaryOp binary_op = BinaryOp::ADD; // BINARY
    Expression* lhs = nullptr;          // UNARY: 操作数; BINARY: 左操作数
    Expression* rhs = nullptr;          // BINARY: 右操作数
    vector<Expression*> args;           // CALL: 实参; SHAPE: 各维

    // 以下由语义分析填写.
    Type type = Type::ERROR;
    const Builtin* builtin = nullptr;   // CALL: 选中的内建重载, 不是内建时为空
};

/* 源码里写出的类型. 张量可以不带形状, 此时由编译器推导. */
struct TypeSpec {
    Type kind = Type::VOID;
    bool shaped = false;        // 是否写了方括号
    vector<Expression*> dims;   // 各维的表达式, 含 UNKNOWN
    SourceLoc loc;
};

/* 语句节点的种类. */
enum class StatementKind {
    BLOCK,     // { ... }. loc 取 '{'
    EMPTY,     // 空语句 ;
    EXPR,      // Expr ;. loc 取表达式起点
    ASSIGN,    // ID = Expr ;. loc 取左侧名字
    DECL,      // [const] Type ID = Expr ;. loc 取变量名
    IF,        // loc 取 'if'
    WHILE,     // loc 取 'while'
    BREAK,
    CONTINUE,
    RETURN,
};

/* 语句节点. kind 决定下面哪些字段有效. */
struct Statement {
    StatementKind kind = StatementKind::EMPTY;
    SourceLoc loc;

    vector<Statement*> stmts;        // BLOCK
    SourceLoc rbrace_loc;            // BLOCK: '}' 的位置, 缺少返回值时报这里

    string name;                     // ASSIGN / DECL: 变量名
    TypeSpec spec;                   // DECL: 声明的类型
    bool is_const = false;           // DECL
    Expression* expr = nullptr;      // EXPR / ASSIGN / DECL / RETURN, 只有 RETURN 可以为空
    Expression* cond = nullptr;      // IF / WHILE
    Statement* then_stmt = nullptr;  // IF
    Statement* else_stmt = nullptr;  // IF, 可以为空
    Statement* body = nullptr;       // WHILE
};

struct Parameter {
    TypeSpec spec;
    string name;
    SourceLoc loc;
};

struct Func {
    TypeSpec ret;
    string name;
    SourceLoc loc;
    vector<Parameter> params;
    Statement* body = nullptr;

    // 由语义分析填写: 形参形状里首次出现的名字, 调用时由实参形状反推.
    vector<string> implicit_dims;
};

/* 层里的可训练权重. */
struct Weight {
    TypeSpec spec;
    string name;
    string init;                  // 初始化方式, 空串表示按秩取默认值
    Expression* scale = nullptr;  // normal 的标准差或 uniform 的半宽, 可以不写
    SourceLoc loc;
};

/* 层的实例, 出现在层内部或文件顶层. */
struct Instance {
    string layer;
    string name;
    vector<Expression*> args;
    SourceLoc layer_loc;
    SourceLoc loc;
};

struct Layer {
    string name;
    SourceLoc loc;
    vector<Parameter> dims;
    vector<Weight*> weights;
    vector<Instance*> instances;
    vector<Func*> methods;  // 语义分析保证恰好一个, 名为 forward
};

struct Import {
    SourceLoc loc;
    string path, alias;
    vector<string> names;
};

/* 单文件语法树, 或名字解析后按依赖顺序合并的整个程序. */
struct Unit {
    vector<Import> imports;
    set<string> exports;
    vector<Statement*> consts;
    vector<Layer*> layers;
    vector<Instance*> instances;
    vector<Func*> funcs;
};

/* 创建一个 kind 与 loc 已填好、其余字段为默认值的节点. */
Expression* create_expression_node(ExpKind kind, SourceLoc loc);
Statement* create_statement_node(StatementKind kind, SourceLoc loc);

const char* type_name(Type type);
const char* unary_name(UnaryOp op);
const char* binary_name(BinaryOp op);

/* 把表达式或类型还原成源码形式, 用于报错和 AST 打印. */
string format_expression(const Expression* expr);
string format_spec(const TypeSpec& spec);

/* 把整棵 AST 缩进打印出来, 每个节点一行, 带 @行:列. 调用前提是语法无错. */
void dump_syntax_tree(const Unit* unit, ostream& out);

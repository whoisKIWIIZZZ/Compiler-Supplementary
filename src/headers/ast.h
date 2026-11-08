// 接口 ②: 语法分析 -> 语义分析 / IR 生成.   负责人: 前端, IR 生成参与评审
//
// 对应文法 (docs/team/Toy-C语法规范.md, 以官方站点 /docs/reference/grammar 为准):
//   CompUnit -> FuncDef+                       ToyC 没有全局变量
//   FuncDef  -> ('int'|'void') ID '(' [Param (',' Param)*] ')' Block
//   Param    -> 'int' ID
//   Stmt     -> Block | ';' | Expr ';' | ID '=' Expr ';'
//             | 'int' ID ['=' Expr] ';' | 'const' 'int' ID '=' Expr ';'
//             | 'if' '(' Expr ')' Stmt ['else' Stmt] | 'while' '(' Expr ')' Stmt
//             | 'break' ';' | 'continue' ';' | 'return' [Expr] ';'
//   Expr     -> 逻辑或 / 逻辑与 / 关系 / 加减 / 乘除模 / 一元 (+ - !) / 基本表达式
//
// 设计约定:
//   * 只有两种节点结构体: Expr 和 Stmt. 每个节点用 kind 字段区分种类,
//     不同种类只用到其中一部分字段 (见各字段注释), 其余字段保持默认值.
//     使用方用 switch (e->kind) 分派.
//   * 节点一律用 new_expr / new_stmt 创建, 用裸指针相互连接.
//     AST 在编译器运行期间一直存在, 不需要释放 (进程退出时由系统回收).
//   * 括号、分号不进 AST; 但每个节点都记 loc, 供报错使用, loc 取哪个 Token 见各种类注释.
//   * 语法允许 `int a;` 省略初值, 此时 expr 为 nullptr; `const int` 一定有初值.
//   * 赋值是语句不是表达式, 所以 Expr 里没有赋值.
//   * AST 不保存符号表信息: 语义分析是选做的, IR 生成自己维护作用域, 不依赖语义分析.
#pragma once

#include <ostream>
#include <string>
#include <vector>

#include "diagnostics.h"
using namespace std;

// ---------------------------------------------------------------- 表达式

enum class ExprKind {
    NUMBER,    // 整数常量          用到: value          loc: 常量 Token
    VARIABLE,  // 变量引用          用到: name           loc: 名字 Token
    UNARY,     // 一元运算 op lhs   用到: unary_op, lhs  loc: 运算符 Token
    BINARY,    // 二元运算 lhs op rhs  用到: binary_op, lhs, rhs  loc: 运算符 Token (除零报这一行)
    CALL,      // 函数调用          用到: name, args     loc: 函数名 Token
};

enum class UnaryOp {
    PLUS,   // +x
    MINUS,  // -x
    NOT,    // !x, 结果为 0 或 1
};

// 下面这个 enum 故意让多个值挤在一行。clang-format 没有"每行放几个"的选项，
// 只能整体跳过。注意标记行后面不能跟任何文字，跟了就不生效。
// clang-format off
enum class BinaryOp
{
    ADD, SUB, MUL, DIV, MOD,  // 算术:  + - * / %
    LT, GT, LE, GE, EQ, NE,   // 关系:  < > <= >= == !=, 结果为 0 或 1
    AND, OR,                  // 逻辑:  && ||, 短路求值, 结果为 0 或 1
};
// clang-format on


struct Expr {
    ExprKind kind = ExprKind::NUMBER;
    SourceLoc loc;

    long long value = 0;                   // NUMBER: 常量的值 (正数, 负号是 UNARY MINUS)
    string name;                      // VARIABLE: 变量名;  CALL: 被调函数名
    UnaryOp unary_op = UnaryOp::PLUS;      // UNARY
    BinaryOp binary_op = BinaryOp::ADD;    // BINARY
    Expr* lhs = nullptr;                   // UNARY: 操作数;  BINARY: 左操作数
    Expr* rhs = nullptr;                   // BINARY: 右操作数
    vector<Expr*> args;               // CALL: 实参, 源码顺序, IR 生成时从左到右求值
};

// ---------------------------------------------------------------- 语句

enum class StmtKind {
    BLOCK,      // { ... }                  用到: stmts, rbrace_loc        loc: '{'
    EMPTY,      // ;                                                        loc: ';'
    EXPR,       // Expr ;                   用到: expr                     loc: 表达式起点
    ASSIGN,     // ID = Expr ;              用到: name, expr               loc: 左侧名字 Token
    DECL,       // [const] int ID [= Expr]; 用到: name, is_const, expr     loc: 变量名 Token
    IF,         // if (cond) then [else]    用到: cond, then_stmt, else_stmt  loc: 'if'
    WHILE,      // while (cond) body        用到: cond, body               loc: 'while'
    BREAK,      // break ;                                                  loc: 'break'
    CONTINUE,   // continue ;                                               loc: 'continue'
    RETURN,     // return [Expr] ;          用到: expr (可为空)             loc: 'return'
};

struct Stmt {
    StmtKind kind = StmtKind::EMPTY;
    SourceLoc loc;

    // BLOCK: 块内语句, 源码顺序. 进入 BLOCK 就开一个新作用域 (函数体最外层除外, 见 FuncDef).
    vector<Stmt*> stmts;
    SourceLoc rbrace_loc;          // BLOCK: '}' 的位置, "int 函数缺少返回" 报这一行

    string name;              // ASSIGN: 被赋值的变量;  DECL: 声明的变量
    bool is_const = false;         // DECL: 是否 const int
    Expr* expr = nullptr;          // EXPR: 表达式;  ASSIGN: 右值;  DECL: 初值 (可为空);
                                   // RETURN: 返回值 (可为空)
    Expr* cond = nullptr;          // IF / WHILE: 条件
    Stmt* then_stmt = nullptr;     // IF: 条件为真时执行
    Stmt* else_stmt = nullptr;     // IF: else 分支, 没有 else 时为空; else 归属最近的 if,
                                   //     else if 链就是 else_stmt 里再套一个 IF
    Stmt* body = nullptr;          // WHILE: 循环体
};

// ---------------------------------------------------------------- 顶层

enum class Type {
    INT,
    VOID,
};

struct Param {
    string name;
    SourceLoc loc;  // 形参名 Token
};

struct FuncDef {
    Type return_type = Type::INT;
    string name;
    SourceLoc loc;              // 函数名 Token
    vector<Param> params;  // 形参都是 int
    // 函数体, kind 一定是 BLOCK. 形参与函数体最外层语句共用同一个作用域
    // (所以 `int f(int a) { int a = 1; }` 是重复声明).
    Stmt* body = nullptr;
};

struct CompUnit {
    vector<FuncDef*> funcs;  // 源码顺序, 至少一个
    SourceLoc end_loc;            // 文件末尾 (Eof Token) 的位置, "缺少 main" 报这一行
};

// 创建一个 kind 与 loc 已填好、其余字段为默认值的节点.
Expr* new_expr(ExprKind kind, SourceLoc loc);
Stmt* new_stmt(StmtKind kind, SourceLoc loc);

// 调试用: 把 AST 缩进打印出来 (不是评测输出, 写到哪里由调用者决定).
void dump(CompUnit* unit, ostream& out);

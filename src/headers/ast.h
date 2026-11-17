/*  接口 ②: 语法分析 -> 语义分析 / IR 生成. 负责人: 前端, IR 生成参与评审.

    对应文法 (docs/team/Toy-C语法规范.md, 以官方站点 /docs/reference/grammar 为准):
      Unit -> Func+          ToyC 没有全局变量
      Func -> ('int'|'void') ID '(' [Parameter (',' Parameter)*] ')' Block
      Parameter    -> 'int' ID
      Statement    -> Block | ';' | Expression ';' | ID '=' Expression ';'
                   | 'int' ID ['=' Expression] ';'
                   | 'const' 'int' ID '=' Expression ';'
                   | 'if' '(' Expression ')' Statement ['else' Statement]
                   | 'while' '(' Expression ')' Statement
                   | 'break' ';' | 'continue' ';' | 'return' [Expression] ';'
      Expression   -> 逻辑或 / 逻辑与 / 关系 / 加减 / 乘除模 / 一元 (+ - !) / 基本表达式

    设计约定:
    只有两种节点结构体 Expression 和 Statement, 用 kind 字段区分种类,
    使用方用 switch (expression->kind) 分派.
    每个节点只用到与它种类相关的字段, 其余字段保持默认值, 见各字段后面的注释.
    节点一律用 create_expression_node 与 create_statement_node 创建, 用裸指针相互连接.
    AST 在编译期间一直存在, 不需要释放.
    括号与分号不进 AST, 但每个节点都记 location 供报错使用,
    取哪个 Token 见各种类后面的注释.
    语法允许 `int a;` 省略初值, 此时 expression 为 nullptr; `const int` 一定有初值.
    赋值是语句不是表达式, 所以 Expression 里没有赋值.
    AST 不保存符号表信息: 语义分析是选做的, IR 生成自己维护作用域, 不依赖语义分析. */
#pragma once

#include <ostream>
#include <string>
#include <vector>

#include "diagnostics.h"
using namespace std;

// ---------------------------------------------------------------- 表达式

/* 表达式节点的种类. location 取哪个 Token 见每个取值后面的注释,
   字段用法见 struct Expression. */
enum class ExpressionKind {
    NUMBER,    // 整数常量. location 取常量 Token
    VARIABLE,  // 变量引用. location 取名字 Token
    UNARY,     // 一元运算 operator operand. location 取运算符 Token
    BINARY,    // 二元运算 left operator right. location 取运算符 Token; 常量除零报这一行
    CALL,      // 函数调用 name(arguments). location 取函数名 Token
};

enum class UnaryOperator {
    PLUS,   // +x, 结果等于 x
    MINUS,  // -x, 结果等于 0 - x
    NOT,    // !x, x 为 0 得 1, 否则得 0
};

/* 二元运算符. 关系与逻辑运算的结果是 0 或 1, 逻辑运算短路求值. */
// 下面这个 enum 故意让多个值挤在一行. clang-format 没有"每行放几个"的选项,
// 只能整体跳过. 注意标记行后面不能跟任何文字, 跟了就不生效.
// clang-format off
enum class BinaryOperator
{
    ADD, SUB, MUL, DIV, MOD,  // 算术: + - * / %, DIV 与 MOD 除数为 0 时报错
    LT, GT, LE, GE, EQ, NE,   // 关系: < > <= >= == !=, 结果为 0 或 1
    AND, OR,                  // 逻辑: && ||, 短路求值, 结果为 0 或 1
};
// clang-format on

/* 表达式节点. kind 决定下面哪些字段有效. */
struct Expression {
    ExpressionKind kind = ExpressionKind::NUMBER;
    SourceLocation location;  // 报错位置

    long long value = 0;               // NUMBER: 常量的值, 存正数, 负号由一元 MINUS 表示
    string name;                       // VARIABLE: 变量名; CALL: 被调函数名
    UnaryOperator unary_operator = UnaryOperator::PLUS;     // UNARY
    BinaryOperator binary_operator = BinaryOperator::ADD;   // BINARY
    Expression* left_operand = nullptr;   // UNARY: 操作数; BINARY: 左操作数
    Expression* right_operand = nullptr;  // BINARY: 右操作数
    vector<Expression*> arguments;        // CALL: 实参, 源码顺序, IR 生成时从左到右求值
};

// ---------------------------------------------------------------- 语句

/* 语句节点的种类. location 取哪个 Token 见每个取值后面的注释,
   字段用法见 struct Statement. */
enum class StatementKind {
    BLOCK,     // { ... }. location 取 '{'
    EMPTY,     // 空语句 ;. location 取 ';'
    EXPR,      // Expression ;. location 取表达式起点
    ASSIGN,    // ID = Expression ;. location 取左侧名字 Token
    DECL,      // [const] int ID [= Expression] ;. location 取变量名 Token
    IF,        // if (condition) then [else]; else 归属最近的 if. location 取 'if'
    WHILE,     // while (condition) body. location 取 'while'
    BREAK,     // break ;. location 取 'break'
    CONTINUE,  // continue ;. location 取 'continue'
    RETURN,    // return [Expression] ;. location 取 'return'
};

/* 语句节点. kind 决定下面哪些字段有效. */
struct Statement {
    StatementKind kind = StatementKind::EMPTY;
    SourceLocation location;  // 报错位置

    // BLOCK: 块内语句, 源码顺序. 进入 BLOCK 开一个新作用域, 函数体最外层除外.
    vector<Statement*> statements;
    SourceLocation right_brace_location;  // BLOCK: '}' 的位置, "int 函数缺少返回" 报这一行

    string name;              // ASSIGN: 被赋值的变量; DECL: 声明的变量
    bool is_const = false;    // DECL: 是否 const int
    // DECL 与 RETURN 的表达式可以为空, 其余种类该字段必非空.
    Expression* expression = nullptr;  // EXPR: 表达式; ASSIGN: 右值; DECL: 初值; RETURN: 返回值
    Expression* condition = nullptr;   // IF / WHILE: 条件
    Statement* then_branch = nullptr;  // IF: 条件为真时执行的分支
    Statement* else_branch = nullptr;  // IF: 条件为假时的分支, 无 else 时为空
    Statement* body = nullptr;         // WHILE: 循环体
};

// ---------------------------------------------------------------- 顶层

/* 函数的返回类型. 形参一律 int. */
enum class Type {
    INT,
    VOID,
};

struct Parameter {
    string name;
    SourceLocation location;  // 形参名的位置
};

struct Func {
    Type return_type = Type::INT;
    string name;
    SourceLocation location;      // 函数名 Token
    vector<Parameter> parameters; // 形参, 都是 int
    // 函数体, kind 一定是 BLOCK. 形参与函数体最外层语句共用同一个作用域,
    // 所以 `int f(int a) { int a = 1; }` 是重复声明.
    Statement* body = nullptr;
};

struct Unit {
    vector<Func*> functions;  // 源码顺序, 至少一个
    SourceLocation end_location;            // 文件末尾 Eof Token 的位置, "缺少 main" 报这一行
};

/* 创建一个 kind 与 location 已填好、其余字段为默认值的表达式节点. */
Expression* create_expression_node(ExpressionKind kind, SourceLocation location);
/* 创建一个 kind 与 location 已填好、其余字段为默认值的语句节点. */
Statement* create_statement_node(StatementKind kind, SourceLocation location);

/*  调试用: 把整棵 AST 缩进打印出来, 每个节点一行. 不是评测输出, 写到哪里由调用方决定.

    输出格式:
      · 每行是 缩进 + 角色前缀 + 节点行, 每层嵌套缩进两格, 位置一律 @行:列 (1-based).
      · 节点行含 种类, 名称或运算符或常量值; Func 行先返回类型后名字,
        Decl 行给出 const 与 int, Unit 行给出 end= 文件末尾位置,
        Block 行给出 end= '}' 的位置, "int 函数缺少返回" 按它报错.
      · 有角色区分的子节点带前缀: Binary 的 left:/right:, Call 的 arg0:/arg1:,
        If 与 While 的 cond:/then:/else:/body:; If 没有 else 时补一行 else: <无>.
    样例:
      Unit end=6:1
        Func int main @1:1
          Block @1:17 end=6:1
            Decl int a @2:5
              Number 1 @2:9
            If @3:5
              cond: Variable i @3:11
              then: Block @3:14 end=5:5
                Break @4:9
              else: <无>
    调用前提: 语法无错, 树是完整可用的; 空指针一律按 <null> 占位打印. */
void dump_syntax_tree(Unit* unit, ostream& out);

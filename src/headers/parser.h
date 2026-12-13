/*  语法分析: 把 Token 序列组成 AST. 由 ToyC 语法分析器扩展而来.
    方法是递归下降, 文法除 "ID =" 与表达式语句需要向前看 2 个 Token 外都是 LL(1). */
#pragma once

#include <string>
#include <vector>

#include "diagnostics.h"
#include "token.h"
#include "ast.h"
using namespace std;

class Parser {
  public:
    Parser(const vector<Token>& toks, Diagnostics& diags);

    /*  解析整个编译单元

        输入: 词法阶段产出的 Token 序列, 以 Eof 结尾, 隐含在 Parser 的状态里.
        过程: 按当前 Token 分派到 const、layer、层实例、函数四种定义, 直到 Eof.
          · 都不匹配时报错, 再调 sync_top 跳到下一个定义开头.
          · 一轮下来位置没前进就强推一个 Token, 避免死循环.
        输出: 新建的 Unit. 有错也返回, 由调用方看 diags 决定是否使用. */
    Unit* parse_unit();

  private:
    const vector<Token>& toks;
    Diagnostics& diags;
    size_t pos = 0;

    const Token& cur() const;

    const Token& peek(size_t n = 0) const;

    bool kind(TokKind kind) const;

    const Token& consume();

    bool match(TokKind k);

    void error(const string& message);

    /*  期望当前 Token 是指定种类, 是就消费掉并返回 true.
        不是则记一条报错并返回 false 且不消费 Token */
    bool expect(TokKind kind, const string& message);

    /*  语句级同步: 跳过 Token 直到 ; } if while return 之前, 后四个留给外层继续处理.
        停在 ; 时顺手把分号消费掉, 让外层能接着解析下一条语句. */
    void sync();

    /* 当前 Token 是不是类型关键字. dim 只能用于形参, 不算在内. */
    bool at_type() const;

    /*  顶层同步: 跳过 Token 直到类型关键字、layer、const 或 Eof. */
    void sync_top();

    size_t error_count() const;

    /*  收尾一条语句: 期间没报过错就要一个分号, 缺分号报错后同步.
        before 是进这条语句前 diags 里的报错条数, 用来判断本轮有没有报过错;
        已经报过错就直接同步, 不重复报缺少分号. */
    void finish_statement(size_t before);

    /* 读一个标识符并写出它的位置; 不是标识符时报"缺少 what", 返回空串. */
    Import parse_import();
    string parse_ref(const string& what, SourceLoc& loc);
    string parse_name(const string& what, SourceLoc& loc);

    /*  解析逗号分隔的表达式列表, 到 close 之前停下, 不消费 close.
        close 是右方括号时, 列表项还可以是未知维度 ?. */
    vector<Expression*> parse_list(TokKind close);

    /* 解析类型, 张量类型后面可以跟一个方括号形状. */
    TypeSpec parse_type();

    Layer* parse_layer();

    /* 解析 param 类型 名字 [= 初始化方式]; . */
    Weight* parse_weight();

    /* 解析层实例 层名 实例名(实参); . */
    Instance* parse_instance();

    /*  解析一个函数定义: 返回类型 名字 ( 形参表 ) 语句块. */
    Func* parse_function();

    /*  解析形参表并把每个形参追加到 params. 形参是类型或 dim 加名字, 逗号分隔. */
    void parse_params(vector<Parameter>& params);

    /*  Block -> '{' Statement* '}'
        返回 BLOCK 节点并记下 '}' 的位置.
        缺左花括号时报错, 但仍把后面的语句读到 '}' 为止, 避免函数体被当成新的函数定义;
        缺右花括号时报错, 用当前 Token 的位置填 right_brace_loc. */
    Statement* parse_state();

    /*  解析单个 Statement, 按当前 Token 分派到对应子规则, 都不匹配时当表达式语句处理. */
    Statement* parse_statement();

    /*  解析 break; 或 continue;, kind 指明是哪一种. 缺分号时报错并同步. */
    Statement* parse_loop_jump(StatementKind kind);

    /*  解析 return [表达式]; . 分号紧跟 return 时返回值为空, 对应 void 函数. */
    Statement* parse_return();

    /*  解析 [const] 类型 名字 = 表达式; . 缺初值时报错. */
    Statement* parse_decl();

    /*  解析赋值语句 名字 = 表达式; . 调用方保证当前是标识符且下一个 Token 是 '='. */
    Statement* parse_assign();

    /*  解析 if ( 条件 ) 语句 [else 语句].
        条件不能为空, 右括号紧跟左括号时报缺少表达式.
        else 就近归属, 由本函数先吃 then 再吃 else 保证. */
    Statement* parse_if();

    /*  解析 while ( 条件 ) 语句.
        条件不能为空, 右括号紧跟左括号时报缺少表达式.
        缺左括号时只报这一条, 不再补报缺右括号, 避免同一条语句连带报出假错误;
        恢复时只吃花括号块或同步到语句边界, 不把下一条语句当成循环体. */
    Statement* parse_while();

    /*  解析表达式语句, 即分号前面一个表达式. */
    Statement* parse_expr_stmt();

    /*  解析表达式, 按优先级分层

        输入: 当前 Token, 隐含在 Parser 的状态里.
        过程: 从低优先级到高优先级逐层下降, 每层把文法里的左递归改写成 while 循环.
          · 分层顺序: parse_or, parse_and, parse_rel, parse_add,
            parse_mul, parse_unary, parse_prim
          · 每层先调下一层解出左操作数, 再在循环里看当前 Token 是否属于本层的运算符.
          · 属于本层就把已经解出的左操作数与新解出的右操作数并成一个新节点, 左操作数换成它. 左结合.
          · 任何一层拿到空操作数就停止, 把 nullptr 逐层传回调用方.
        输出: 表达式节点; 解析失败返回 nullptr.
        说明: 本函数只有一行, 要连同上面这条链一起看才算一个完整算法. */
    Expression* parse_expr();

    Expression* parse_or();

    Expression* parse_and();

    Expression* parse_rel();

    Expression* parse_add();

    bool is_mul_op() const;

    Expression* parse_mul();

    Expression* parse_unary();

    /*  解析基本表达式: 常量、变量、调用、形状列表、括号表达式.
        都不匹配时报缺少表达式并返回 nullptr, 调用方遇空就停止向上构造. */
    Expression* parse_prim();

    static Expression* build_binary(BinaryOp op, SourceLoc loc, Expression* lhs, Expression* rhs);
};

/*  把 Token 序列组装成整棵 AST.
    tokens 是 tokenize() 的结果, 以 Eof 结尾; 报错写入 diags.
    发现语法错误时, 每个错误记一条报错, 位置取发现错误时手上那个意外 Token 的行.
    记完用 panic-mode 恢复, 同步集合为 ; } if while return, 尽量把全部错误都报出来.
    即使有错也返回一棵可能不完整的树;
    调用方看到 diags.has_errors() 后不得再使用这棵树. */
Unit* parse_token_sequence(const vector<Token>& tokens, Diagnostics& diags);

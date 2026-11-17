/*  递归下降.
    出错时不停下来, 而是报一条错后用 panic-mode 同步到可以继续的位置, 尽量把全部错误报完.
    同步集合有两个: synchronize_statement_boundary 停在语句边界, 给语句内部用;
    synchronize_function_boundary 停在函数定义开头, 给顶层用.
    文法依据是 headers/ast.h 文件头与 docs/team/Toy-C语法规范.md, 每条文法规则对应一个 parse 方法.
    内部实现放在匿名命名空间的 Parser 类里. */
#include "headers/parser.h"

#include <ostream>
#include <string>
#include <vector>

using namespace std;

namespace {

class Parser {
  public:
    Parser(const vector<Token>& toks, Diagnostics& diags) : toks(toks), diags(diags) {}

    /*  解析整个编译单元

        输入: 词法阶段产出的 Token 序列, 以 Eof 结尾, 隐含在 Parser 的状态里.
        过程: 反复读函数定义, 直到当前 Token 是 Eof.
          · 当前是 int 或 void 时, 调 parse_function_definition 读一个函数定义, 追加进 functions.
          · 否则报 Lack of function definition, 再调 synchronize_function_boundary
            跳到下一个函数定义开头.
          · 用 before 记下本轮起点; 一轮下来位置没前进就强推一个 Token, 避免死循环.
          · 一个函数定义都没读到且还没报过错时, 补报一条 Lack of function definition.
          · 收尾把当前 Token 的位置写进 end_loc, 供语义分析报缺少 main.
        输出: 新建的 Unit. 有错也返回, 由调用方看 diags 决定是否使用. */
    Unit* parse_compilation_unit() {
        auto* unit = new Unit;
        while (!is_token_kind(TokenKind::Eof)) {
            size_t before = pos;
            if (is_token_kind(TokenKind::KwInt) || is_token_kind(TokenKind::KwVoid)) {
                unit->funcs.push_back(parse_function_definition());
            } else {
                report_token_error("Lack of function definition");
                synchronize_function_boundary();
            }
            if (pos == before && !is_token_kind(TokenKind::Eof)) {
                consume_current_token();
            }
        }

        if (unit->funcs.empty() && !diags.has_errors()) {
            report_token_error("Lack of function definition");
        }

        unit->end_loc = current_token().loc;
        return unit;
    }

  private:
    const vector<Token>& toks;
    Diagnostics& diags;
    size_t pos = 0;

    const Token& current_token() const {
        return toks[pos];
    }

    const Token& peek_token(size_t n = 0) const {
        size_t i = pos + n;
        if (i >= toks.size()) {
            i = toks.size() - 1;
        }
        return toks[i];
    }

    bool is_token_kind(TokenKind kind) const {
        return current_token().kind == kind;
    }

    const Token& consume_current_token() {
        const Token& tok = current_token();
        if (tok.kind != TokenKind::Eof) {
            ++pos;
        }
        return tok;
    }

    bool match_token(TokenKind kind) {
        if (!is_token_kind(kind)) {
            return false;
        }
        consume_current_token();
        return true;
    }

    void report_token_error(const string& message) {
        const Token& now = current_token();
        diags.report_error(now.loc, message);
    }

    /*  期望当前 Token 是指定种类, 是就消费掉并返回 true.
        不是则记一条报错并返回 false, 不消费 Token, 要不要同步由调用方决定. */
    bool expect_token_kind(TokenKind kind, const string& message) {
        if (match_token(kind)) {
            return true;
        }
        report_token_error(message);
        return false;
    }

    /*  语句级同步: 跳过 Token 直到 ; } if while return 之前, 后四个留给外层继续处理.
        停在 ; 时顺手把分号消费掉, 让外层能接着解析下一条语句. */
    void synchronize_statement_boundary() {
        while (true) {
            if (is_token_kind(TokenKind::Eof)) {
                break;
            }

            const bool at_boundary =
                is_token_kind(TokenKind::Semicolon) || is_token_kind(TokenKind::RBrace) ||
                is_token_kind(TokenKind::KwIf) || is_token_kind(TokenKind::KwWhile) ||
                is_token_kind(TokenKind::KwReturn);
            if (at_boundary) {
                break;
            }

            consume_current_token();
        }
        match_token(TokenKind::Semicolon);
    }

    /*  顶层同步: 跳过 Token 直到 int、void 或 Eof, 即下一个函数定义的开头. */
    void synchronize_function_boundary() {
        while (true) {
            if (is_token_kind(TokenKind::Eof)) {
                break;
            }

            const bool starts_int_function = is_token_kind(TokenKind::KwInt);
            const bool starts_void_function = is_token_kind(TokenKind::KwVoid);
            if (starts_int_function || starts_void_function) {
                break;
            }

            consume_current_token();
        }
    }

    size_t count_reported_errors() const {
        return diags.get_all_diagnostics().size();
    }

    /*  收尾一条语句: 期间没报过错就要一个分号, 缺分号报错后同步.
        before 是进这条语句前 diags 里的报错条数, 用来判断本轮有没有报过错;
        已经报过错就直接同步, 不重复报缺少分号. */
    void finish_statement(size_t before) {
        if (count_reported_errors() > before) {
            // 已经报过错就直接同步
            synchronize_statement_boundary();
        } else if (!expect_token_kind(TokenKind::Semicolon, "Lack of ';'")) {
            synchronize_statement_boundary();
        }
    }

    /*  解析一个函数定义: 返回类型 名字 ( 形参表 ) 语句块.
        返回类型不是 int 或 void 时按 int 处理, 名字缺失时留空, 两种情况都记报错.
        有错也返回一个 Func, 由调用方看 diags 决定是否使用. */
    Func* parse_function_definition() {
        const Token& type_tok = consume_current_token();
        auto* fn = new Func;
        fn->return_type = (type_tok.kind == TokenKind::KwVoid ? Type::VOID : Type::INT);
        fn->loc = type_tok.loc;

        if (is_token_kind(TokenKind::Ident)) {
            const Token& name = consume_current_token();
            fn->name = name.lexeme;
            fn->loc = name.loc;
        } else {
            report_token_error("Lack of function name");
        }

        expect_token_kind(TokenKind::LParen, "Lack of '('");
        if (!is_token_kind(TokenKind::RParen)) {
            parse_parameter_list(fn->params);
        }
        expect_token_kind(TokenKind::RParen, "Lack of ')'");
        fn->body = parse_statement_block();
        return fn;
    }

    /*  解析形参表并把每个形参追加到 params. 形参一律是 int 加名字, 逗号分隔.*/
    void parse_parameter_list(vector<Parameter>& params) {
        while (!is_token_kind(TokenKind::RParen) && !is_token_kind(TokenKind::LBrace) &&
               !is_token_kind(TokenKind::Eof)) {
            if (!is_token_kind(TokenKind::KwInt)) {
                report_token_error("Lack of 'int'");
                while (!is_token_kind(TokenKind::Comma) && !is_token_kind(TokenKind::RParen) &&
                       !is_token_kind(TokenKind::LBrace) && !is_token_kind(TokenKind::Eof)) {
                    consume_current_token();
                }
                if (!match_token(TokenKind::Comma)) {
                    break;
                }
                continue;
            }

            consume_current_token();
            if (is_token_kind(TokenKind::Ident)) {
                const Token& name = consume_current_token();
                Parameter param;
                param.name = name.lexeme;
                param.loc = name.loc;
                params.push_back(param);
            } else {
                report_token_error("Lack of parameter name");
            }
            if (!match_token(TokenKind::Comma)) {
                break;
            }
        }
    }

    /*  解析一个语句块 { 语句* }, 返回 BLOCK 节点并记下 '}' 的位置.
        缺左花括号时报错并返回空块; 缺右花括号时报错, 用当前 Token 的位置填
        right_brace_loc. */
    Statement* parse_statement_block() {
        if (!is_token_kind(TokenKind::LBrace)) {
            report_token_error("Lack of '{'");
            return create_statement_node(StatementKind::BLOCK, current_token().loc);
        }

        const Token& open = consume_current_token();
        auto* block = create_statement_node(StatementKind::BLOCK, open.loc);
        while (!is_token_kind(TokenKind::RBrace) && !is_token_kind(TokenKind::Eof)) {
            size_t before = pos;
            Statement* stmt = parse_statement();
            if (stmt) {
                block->stmts.push_back(stmt);
            }
            if (pos == before && !is_token_kind(TokenKind::Eof)) {
                consume_current_token();
            }
        }

        if (is_token_kind(TokenKind::RBrace)) {
            block->rbrace_loc = current_token().loc;
            consume_current_token();
        } else {
            block->rbrace_loc = current_token().loc;
            report_token_error("Lack of '}'");
        }
        return block;
    }

    /*  解析一条语句, 按当前 Token 分派到对应子规则, 都不匹配时当表达式语句处理. */
    Statement* parse_statement() {
        if (is_token_kind(TokenKind::LBrace)) {
            return parse_statement_block();
        }
        if (is_token_kind(TokenKind::Semicolon)) {
            const Token& semi = consume_current_token();
            return create_statement_node(StatementKind::EMPTY, semi.loc);
        }
        if (is_token_kind(TokenKind::KwInt) || is_token_kind(TokenKind::KwConst)) {
            return parse_variable_declaration();
        }
        if (is_token_kind(TokenKind::KwIf)) {
            return parse_if_statement();
        }
        if (is_token_kind(TokenKind::KwWhile)) {
            return parse_while_statement();
        }
        if (is_token_kind(TokenKind::KwBreak)) {
            return parse_loop_jump(StatementKind::BREAK);
        }
        if (is_token_kind(TokenKind::KwContinue)) {
            return parse_loop_jump(StatementKind::CONTINUE);
        }
        if (is_token_kind(TokenKind::KwReturn)) {
            return parse_return_statement();
        }
        if (is_token_kind(TokenKind::KwElse)) {
            // 多余的 else: 报错后把它后面那条语句解析完再丢掉, 否则花括号会配错对.
            const Token& keyword = consume_current_token();
            diags.report_error(keyword.loc, "unexpected 'else'");
            if (!is_token_kind(TokenKind::Semicolon) && !is_token_kind(TokenKind::RBrace) &&
                !is_token_kind(TokenKind::Eof)) {
                parse_statement();
            }
            return create_statement_node(StatementKind::EMPTY, keyword.loc);
        }
        if (is_token_kind(TokenKind::Ident) && peek_token(1).kind == TokenKind::Assign) {
            return parse_assignment_statement();
        }
        return parse_expression_statement();
    }

    /*  解析 break; 或 continue;, kind 指明是哪一种. 缺分号时报错并同步. */
    Statement* parse_loop_jump(StatementKind kind) {
        const Token& keyword = consume_current_token();
        auto* stmt = create_statement_node(kind, keyword.loc);
        if (!expect_token_kind(TokenKind::Semicolon, "Lack of ';'")) {
            synchronize_statement_boundary();
        }
        return stmt;
    }

    /*  解析 return [表达式]; . 分号紧跟 return 时返回值为空, 对应 void 函数. */
    Statement* parse_return_statement() {
        const Token& keyword = consume_current_token();
        auto* stmt = create_statement_node(StatementKind::RETURN, keyword.loc);
        size_t before = count_reported_errors();
        if (!is_token_kind(TokenKind::Semicolon) && !is_token_kind(TokenKind::RBrace) &&
            !is_token_kind(TokenKind::Eof)) {
            stmt->expr = parse_expression();
        }
        finish_statement(before);
        return stmt;
    }

    /*  解析 [const] int 名字 [= 表达式]; . const 声明缺初值时报 Lack of '='. */
    Statement* parse_variable_declaration() {
        size_t before = count_reported_errors();
        bool is_const = match_token(TokenKind::KwConst);
        expect_token_kind(TokenKind::KwInt, "Lack of 'int'");

        SourceLocation loc = current_token().loc;
        string name;
        if (is_token_kind(TokenKind::Ident)) {
            const Token& name_tok = consume_current_token();
            name = name_tok.lexeme;
            loc = name_tok.loc;
        } else {
            report_token_error("Lack of identifier");
        }

        auto* stmt = create_statement_node(StatementKind::DECL, loc);
        stmt->name = name;
        stmt->is_const = is_const;
        if (match_token(TokenKind::Assign)) {
            stmt->expr = parse_expression();
        } else if (is_const) {
            report_token_error("Lack of '='");
        }
        finish_statement(before);
        return stmt;
    }

    /*  解析赋值语句 名字 = 表达式; . 调用方保证当前是标识符且下一个 Token 是 '='. */
    Statement* parse_assignment_statement() {
        const Token& name = consume_current_token();
        consume_current_token();
        auto* stmt = create_statement_node(StatementKind::ASSIGN, name.loc);
        stmt->name = name.lexeme;
        size_t before = count_reported_errors();
        stmt->expr = parse_expression();
        finish_statement(before);
        return stmt;
    }

    /*  解析 if ( 条件 ) 语句 [else 语句].
        条件不能为空, 右括号紧跟左括号时报 Lack of expression.
        else 就近归属, 由本函数先吃 then 再吃 else 保证. */
    Statement* parse_if_statement() {
        const Token& keyword = consume_current_token();
        auto* stmt = create_statement_node(StatementKind::IF, keyword.loc);
        bool has_lparen = expect_token_kind(TokenKind::LParen, "Lack of '('");
        if (has_lparen && is_token_kind(TokenKind::RParen)) {
            report_token_error("Lack of expression");
        } else if (!is_token_kind(TokenKind::RParen) && !is_token_kind(TokenKind::LBrace) &&
                   !is_token_kind(TokenKind::Eof)) {
            stmt->cond = parse_expression();
        }
        expect_token_kind(TokenKind::RParen, "Lack of ')'");
        stmt->then_stmt = parse_statement();
        if (match_token(TokenKind::KwElse)) {
            stmt->else_stmt = parse_statement();
        }
        return stmt;
    }

    /*  解析 while ( 条件 ) 语句.
        条件不能为空, 右括号紧跟左括号时报 Lack of expression.
        缺左括号时只报这一条, 不再补报缺右括号, 避免同一条语句连带报出假错误;
        恢复时只吃花括号块或同步到语句边界, 不把下一条语句当成循环体. */
    Statement* parse_while_statement() {
        const Token& keyword = consume_current_token();
        auto* stmt = create_statement_node(StatementKind::WHILE, keyword.loc);
        bool has_lparen = expect_token_kind(TokenKind::LParen, "Lack of '('");
        if (has_lparen && is_token_kind(TokenKind::RParen)) {
            report_token_error("Lack of expression");
        } else if (!is_token_kind(TokenKind::RParen) && !is_token_kind(TokenKind::LBrace) &&
                   !is_token_kind(TokenKind::Eof)) {
            stmt->cond = parse_expression();
        }

        // 左括号丢了, 右括号的位置无从判断; 不补报, 直接进入恢复流程.
        if (has_lparen) {
            expect_token_kind(TokenKind::RParen, "Lack of ')'");
        }

        if (!has_lparen) {
            if (is_token_kind(TokenKind::LBrace)) {
                stmt->body = parse_statement_block();
            } else {
                // 缺右括号时同步到语句边界, 用空体占位, 避免吃掉下一条语句.
                synchronize_statement_boundary();
                stmt->body = create_statement_node(StatementKind::EMPTY, current_token().loc);
            }
            return stmt;
        }

        stmt->body = parse_statement();
        return stmt;
    }

    /*  解析表达式语句, 即分号前面一个表达式. */
    Statement* parse_expression_statement() {
        auto* stmt = create_statement_node(StatementKind::EXPR, current_token().loc);
        size_t before = count_reported_errors();
        stmt->expr = parse_expression();
        finish_statement(before);
        return stmt;
    }

    /*  解析表达式, 按优先级分层

        输入: 当前 Token, 隐含在 Parser 的状态里.
        过程: 从低优先级到高优先级逐层下降, 每层把文法里的左递归改写成 while 循环.
          · 分层顺序: parse_or_expression, parse_and_expression, parse_relation_expression,
            parse_additive_expression, parse_multiplicative_expression, parse_unary_expression,
            parse_primary_expression, 越往后结合得越紧.
          · 每层先调下一层解出左操作数, 再在循环里看当前 Token 是否属于本层的运算符.
          · 属于本层就把已经解出的左操作数与新解出的右操作数并成一个新节点, 左操作数换成它.
            这样结合性自然向左, 不需要显式回退.
          · 任何一层拿到空操作数就停止, 把 nullptr 逐层传回调用方.
        输出: 表达式节点; 解析失败返回 nullptr.
        说明: 本函数只有一行, 要连同上面这条链一起看才算一个完整算法. */
    Expression* parse_expression() {
        return parse_or_expression();
    }

    Expression* parse_or_expression() {
        Expression* lhs = parse_and_expression();
        while (lhs && is_token_kind(TokenKind::OrOr)) {
            const Token& tok = consume_current_token();
            Expression* rhs = parse_and_expression();
            if (!rhs) {
                break;
            }
            lhs = build_binary_expression(BinaryOperator::OR, tok.loc, lhs, rhs);
        }
        return lhs;
    }

    Expression* parse_and_expression() {
        Expression* lhs = parse_relation_expression();
        while (lhs && is_token_kind(TokenKind::AndAnd)) {
            const Token& tok = consume_current_token();
            Expression* rhs = parse_relation_expression();
            if (!rhs) {
                break;
            }
            lhs = build_binary_expression(BinaryOperator::AND, tok.loc, lhs, rhs);
        }
        return lhs;
    }

    Expression* parse_relation_expression() {
        Expression* lhs = parse_additive_expression();
        while (lhs) {
            BinaryOperator op;
            switch (current_token().kind) {
                case TokenKind::Lt: op = BinaryOperator::LT; break;
                case TokenKind::Gt: op = BinaryOperator::GT; break;
                case TokenKind::Le: op = BinaryOperator::LE; break;
                case TokenKind::Ge: op = BinaryOperator::GE; break;
                case TokenKind::Eq: op = BinaryOperator::EQ; break;
                case TokenKind::Ne: op = BinaryOperator::NE; break;
                default: return lhs;
            }
            const Token& tok = consume_current_token();
            Expression* rhs = parse_additive_expression();
            if (!rhs) {
                break;
            }
            lhs = build_binary_expression(op, tok.loc, lhs, rhs);
        }
        return lhs;
    }

    Expression* parse_additive_expression() {
        Expression* lhs = parse_multiplicative_expression();
        while (lhs && (is_token_kind(TokenKind::Plus) || is_token_kind(TokenKind::Minus))) {
            const Token& tok = consume_current_token();
            BinaryOperator binary_op =
                tok.kind == TokenKind::Plus ? BinaryOperator::ADD : BinaryOperator::SUB;
            Expression* rhs = parse_multiplicative_expression();
            if (!rhs) {
                break;
            }
            lhs = build_binary_expression(binary_op, tok.loc, lhs, rhs);
        }
        return lhs;
    }

    bool is_multiplicative_operator() const {
        const bool is_star = is_token_kind(TokenKind::Star);
        const bool is_slash = is_token_kind(TokenKind::Slash);
        const bool is_percent = is_token_kind(TokenKind::Percent);
        return is_star || is_slash || is_percent;
    }

    Expression* parse_multiplicative_expression() {
        Expression* lhs = parse_unary_expression();
        while (lhs && is_multiplicative_operator()) {
            const Token& tok = consume_current_token();
            BinaryOperator binary_op = BinaryOperator::MUL;
            if (tok.kind == TokenKind::Slash) {
                binary_op = BinaryOperator::DIV;
            }
            if (tok.kind == TokenKind::Percent) {
                binary_op = BinaryOperator::MOD;
            }
            Expression* rhs = parse_unary_expression();
            if (!rhs) {
                break;
            }
            lhs = build_binary_expression(binary_op, tok.loc, lhs, rhs);
        }
        return lhs;
    }

    Expression* parse_unary_expression() {
        if (is_token_kind(TokenKind::Plus) || is_token_kind(TokenKind::Minus) ||
            is_token_kind(TokenKind::Not)) {
            const Token& tok = consume_current_token();
            Expression* operand = parse_unary_expression();
            if (!operand) {
                return nullptr;
            }

            auto* expr = create_expression_node(ExpressionKind::UNARY, tok.loc);
            if (tok.kind == TokenKind::Minus) {
                expr->unary_op = UnaryOperator::MINUS;
            }
            if (tok.kind == TokenKind::Not) {
                expr->unary_op = UnaryOperator::NOT;
            }
            expr->lhs = operand;
            return expr;
        }
        return parse_primary_expression();
    }

    /*  解析基本表达式

        输入: 当前 Token, 隐含在 Parser 的状态里.
        过程: 按当前 Token 分四种互斥情况.
          · 整数常量: 消费它, 产出 NUMBER 节点, value 取 Token 里已算好的数值.
          · 标识符后面跟左括号: 产出 CALL 节点, 走实参循环, 每个实参递归调 parse_expression;
            逗号后面直接是右括号或 Eof 时报 Lack of expression 并跳出循环.
          · 标识符后面跟其他: 产出 VARIABLE 节点.
          · 左括号: 递归调 parse_expression, 再要一个右括号.
          · 都不是: 报 Lack of expression.
        输出: 表达式节点. 最后一种情况返回 nullptr, 调用方遇空就停止向上构造. */
    Expression* parse_primary_expression() {
        if (is_token_kind(TokenKind::IntConst)) {
            const Token& tok = consume_current_token();
            auto* expr = create_expression_node(ExpressionKind::NUMBER, tok.loc);
            expr->value = tok.value;
            return expr;
        }

        if (is_token_kind(TokenKind::Ident)) {
            const Token& name = consume_current_token();
            if (match_token(TokenKind::LParen)) {
                auto* expr = create_expression_node(ExpressionKind::CALL, name.loc);
                expr->name = name.lexeme;
                if (!is_token_kind(TokenKind::RParen)) {
                    while (true) {
                        Expression* arg = parse_expression();
                        if (arg) {
                            expr->args.push_back(arg);
                        }
                        if (!match_token(TokenKind::Comma)) {
                            break;
                        }
                        if (is_token_kind(TokenKind::RParen) || is_token_kind(TokenKind::Eof)) {
                            report_token_error("Lack of expression");
                            break;
                        }
                    }
                }
                expect_token_kind(TokenKind::RParen, "Lack of ')'");
                return expr;
            }

            auto* expr = create_expression_node(ExpressionKind::VARIABLE, name.loc);
            expr->name = name.lexeme;
            return expr;
        }

        if (match_token(TokenKind::LParen)) {
            Expression* expr = parse_expression();
            expect_token_kind(TokenKind::RParen, "Lack of ')'");
            return expr;
        }

        report_token_error("Lack of expression");
        return nullptr;
    }

    static Expression* build_binary_expression(BinaryOperator op, SourceLocation loc,
                                               Expression* lhs, Expression* rhs) {
        auto* expr = create_expression_node(ExpressionKind::BINARY, loc);
        expr->binary_op = op;
        expr->lhs = lhs;
        expr->rhs = rhs;
        return expr;
    }
};

const char* unary_operator_name(UnaryOperator op) {
    switch (op) {
        case UnaryOperator::PLUS: return "+";
        case UnaryOperator::MINUS: return "-";
        case UnaryOperator::NOT: return "!";
    }
    return "?";
}

const char* binary_operator_name(BinaryOperator op) {
    switch (op) {
        case BinaryOperator::ADD: return "+";
        case BinaryOperator::SUB: return "-";
        case BinaryOperator::MUL: return "*";
        case BinaryOperator::DIV: return "/";
        case BinaryOperator::MOD: return "%";
        case BinaryOperator::LT: return "<";
        case BinaryOperator::GT: return ">";
        case BinaryOperator::LE: return "<=";
        case BinaryOperator::GE: return ">=";
        case BinaryOperator::EQ: return "==";
        case BinaryOperator::NE: return "!=";
        case BinaryOperator::AND: return "&&";
        case BinaryOperator::OR: return "||";
    }
    return "?";
}

/* 把一行节点连同缩进与角色前缀写出去, depth 直接按空格数计, 子层加 2. */
void print_dump_line(ostream& out, int depth, const string& prefix, const string& content) {
    out << string(depth, ' ') << prefix << content << '\n';
}

/* 位置统一写成 @行:列, 与报错输出一致, 行列号都从 1 起. */
string format_dump_location(SourceLocation loc) {
    return "@" + to_string(loc.line) + ":" + to_string(loc.column);
}

/* Type 的调试名, 拼写与源码一致. */
const char* type_name(Type type) {
    switch (type) {
        case Type::INT: return "int";
        case Type::VOID: return "void";
    }
    return "?";
}

/*  把表达式缩进打印出来, 每下一层深度加 2, prefix 写父节点给的角色 (left: 等).
    expr 为空时按 <null> 占位打印. */
void dump_expression_tree(const Expression* expr, ostream& out, int depth, const string& prefix) {
    if (!expr) {
        print_dump_line(out, depth, prefix, "<null>");
        return;
    }

    string content;
    switch (expr->kind) {
        case ExpressionKind::NUMBER: content = "Number " + to_string(expr->value); break;
        case ExpressionKind::VARIABLE: content = "Variable " + expr->name; break;
        case ExpressionKind::UNARY:
            content = string("Unary ") + unary_operator_name(expr->unary_op);
            break;
        case ExpressionKind::BINARY:
            content = string("Binary ") + binary_operator_name(expr->binary_op);
            break;
        case ExpressionKind::CALL: content = "Call " + expr->name; break;
    }
    content += ' ' + format_dump_location(expr->loc);
    print_dump_line(out, depth, prefix, content);

    // 各种类只递归自己有的子节点, 顺序与源码阅读顺序一致.
    switch (expr->kind) {
        case ExpressionKind::UNARY: dump_expression_tree(expr->lhs, out, depth + 2, ""); break;
        case ExpressionKind::BINARY:
            dump_expression_tree(expr->lhs, out, depth + 2, "left: ");
            dump_expression_tree(expr->rhs, out, depth + 2, "right: ");
            break;
        case ExpressionKind::CALL:
            for (size_t i = 0; i < expr->args.size(); ++i) {
                dump_expression_tree(expr->args[i], out, depth + 2, "arg" + to_string(i) + ": ");
            }
            break;
        case ExpressionKind::NUMBER:
        case ExpressionKind::VARIABLE: break;
    }
}

/*  把语句缩进打印出来, 每下一层深度加 2, prefix 写父节点给的角色 (cond: 等).
    stmt 为空时按 <null> 占位打印. */
void dump_statement_tree(const Statement* stmt, ostream& out, int depth, const string& prefix) {
    if (!stmt) {
        print_dump_line(out, depth, prefix, "<null>");
        return;
    }

    string content;
    switch (stmt->kind) {
        case StatementKind::BLOCK: content = "Block"; break;
        case StatementKind::EMPTY: content = "Empty"; break;
        case StatementKind::EXPR: content = "ExprStmt"; break;
        case StatementKind::ASSIGN: content = "Assign " + stmt->name; break;
        case StatementKind::DECL:
            content = stmt->is_const ? "Decl const int " : "Decl int ";
            content += stmt->name;
            break;
        case StatementKind::IF: content = "If"; break;
        case StatementKind::WHILE: content = "While"; break;
        case StatementKind::BREAK: content = "Break"; break;
        case StatementKind::CONTINUE: content = "Continue"; break;
        case StatementKind::RETURN: content = "Return"; break;
    }
    content += ' ' + format_dump_location(stmt->loc);
    // Block 额外给出 '}' 的位置, "int 函数缺少返回" 按它报错.
    if (stmt->kind == StatementKind::BLOCK) {
        content +=
            " end=" + to_string(stmt->rbrace_loc.line) + ':' + to_string(stmt->rbrace_loc.column);
    }
    print_dump_line(out, depth, prefix, content);

    switch (stmt->kind) {
        case StatementKind::BLOCK:
            for (const Statement* child : stmt->stmts) {
                dump_statement_tree(child, out, depth + 2, "");
            }
            break;
        case StatementKind::EXPR:
        case StatementKind::ASSIGN:
        case StatementKind::DECL:
        case StatementKind::RETURN:
            // DECL 与 RETURN 的表达式可以为空, 为空时该节点自然没有子行.
            if (stmt->expr) {
                dump_expression_tree(stmt->expr, out, depth + 2, "");
            }
            break;
        case StatementKind::IF:
            dump_expression_tree(stmt->cond, out, depth + 2, "cond: ");
            dump_statement_tree(stmt->then_stmt, out, depth + 2, "then: ");
            // 没有 else 时补一行占位, 与漏打 else 的情况明确区分.
            if (stmt->else_stmt) {
                dump_statement_tree(stmt->else_stmt, out, depth + 2, "else: ");
            } else {
                print_dump_line(out, depth + 2, "else: ", "<无>");
            }
            break;
        case StatementKind::WHILE:
            dump_expression_tree(stmt->cond, out, depth + 2, "cond: ");
            dump_statement_tree(stmt->body, out, depth + 2, "body: ");
            break;
        case StatementKind::EMPTY:
        case StatementKind::BREAK:
        case StatementKind::CONTINUE: break;
    }
}

}  // namespace

Unit* parse_token_sequence(const vector<Token>& tokens, Diagnostics& diags) {
    Parser parser(tokens, diags);
    return parser.parse_compilation_unit();
}

/*  把整棵 AST 缩进打印出来. Unit 行给出文件末尾位置, Func 行给出返回类型,
    Param 给出形参名与位置, 其余节点由 dump_statement_tree 递归打印. */
void dump_syntax_tree(Unit* unit, ostream& out) {
    if (!unit) {
        out << "<null>\n";
        return;
    }

    // 文件末尾位置单独成行, "缺少 main" 按它报错.
    out << "Unit end=" << unit->end_loc.line << ':' << unit->end_loc.column << '\n';

    for (const Func* fn : unit->funcs) {
        // 函数行先写返回类型再写名字, 与源码的阅读顺序一致.
        string function_line = string("Func ") + type_name(fn->return_type);
        function_line += ' ';
        function_line += fn->name;
        function_line += ' ' + format_dump_location(fn->loc);
        print_dump_line(out, 0, "", function_line);

        for (const Parameter& param : fn->params) {
            string parameter_line = string("Param int ") + param.name;
            parameter_line += ' ' + format_dump_location(param.loc);
            print_dump_line(out, 2, "", parameter_line);
        }

        // 函数体一定是 Block, 形参与它共用最外层作用域.
        dump_statement_tree(fn->body, out, 2, "");
    }
}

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
    Parser(const vector<Token>& tokens, Diagnostics& diagnostics)
        : tokens(tokens), diagnostics(diagnostics) {}

    /*  解析整个编译单元

        输入: 词法阶段产出的 Token 序列, 以 Eof 结尾, 隐含在 Parser 的状态里.
        过程: 反复读函数定义, 直到当前 Token 是 Eof.
          · 当前是 int 或 void 时, 调 parse_function_definition 读一个函数定义, 追加进 functions.
          · 否则报 Lack of function definition, 再调 synchronize_function_boundary
            跳到下一个函数定义开头.
          · 用 position_before 记下本轮起点; 一轮下来位置没前进就强推一个 Token, 避免死循环.
          · 一个函数定义都没读到且还没报过错时, 补报一条 Lack of function definition.
          · 收尾把当前 Token 的位置写进 end_location, 供语义分析报缺少 main.
        输出: 新建的 Unit. 有错也返回, 由调用方看 diagnostics 决定是否使用. */
    Unit* parse_compilation_unit() {
        auto* unit = new Unit;
        while (!is_current_token_kind(TokenKind::Eof)) {
            size_t position_before = position;
            if (is_current_token_kind(TokenKind::KwInt) ||
                is_current_token_kind(TokenKind::KwVoid)) {
                unit->functions.push_back(parse_function_definition());
            } else {
                report_current_token_error("Lack of function definition");
                synchronize_function_boundary();
            }
            if (position == position_before && !is_current_token_kind(TokenKind::Eof)) {
                consume_current_token();
            }
        }

        if (unit->functions.empty() && !diagnostics.has_errors()) {
            report_current_token_error("Lack of function definition");
        }

        unit->end_location = current_token().location;
        return unit;
    }

  private:
    const vector<Token>& tokens;
    Diagnostics& diagnostics;
    size_t position = 0;

    const Token& current_token() const {
        return tokens[position];
    }

    const Token& peek_token(size_t offset = 0) const {
        size_t index = position + offset;
        if (index >= tokens.size()) {
            index = tokens.size() - 1;
        }
        return tokens[index];
    }

    bool is_current_token_kind(TokenKind kind) const {
        return current_token().kind == kind;
    }

    const Token& consume_current_token() {
        const Token& token = current_token();
        if (token.kind != TokenKind::Eof) {
            ++position;
        }
        return token;
    }

    bool consume_token_if_matches(TokenKind kind) {
        if (!is_current_token_kind(kind)) {
            return false;
        }
        consume_current_token();
        return true;
    }

    void report_current_token_error(const string& message) {
        const Token& token = current_token();
        diagnostics.report_error(token.location, message);
    }

    /*  期望当前 Token 是指定种类, 是就消费掉并返回 true.
        不是则记一条报错并返回 false, 不消费 Token, 要不要同步由调用方决定. */
    bool expect_token_kind(TokenKind kind, const string& message) {
        if (consume_token_if_matches(kind)) {
            return true;
        }
        report_current_token_error(message);
        return false;
    }

    /*  语句级同步: 跳过 Token 直到 ; } if while return 之前, 后四个留给外层继续处理.
        停在 ; 时顺手把分号消费掉, 让外层能接着解析下一条语句. */
    void synchronize_statement_boundary() {
        while (true) {
            if (is_current_token_kind(TokenKind::Eof)) {
                break;
            }

            const bool at_boundary = is_current_token_kind(TokenKind::Semicolon) ||
                                     is_current_token_kind(TokenKind::RBrace) ||
                                     is_current_token_kind(TokenKind::KwIf) ||
                                     is_current_token_kind(TokenKind::KwWhile) ||
                                     is_current_token_kind(TokenKind::KwReturn);
            if (at_boundary) {
                break;
            }

            consume_current_token();
        }
        consume_token_if_matches(TokenKind::Semicolon);
    }

    /*  顶层同步: 跳过 Token 直到 int、void 或 Eof, 即下一个函数定义的开头. */
    void synchronize_function_boundary() {
        while (true) {
            if (is_current_token_kind(TokenKind::Eof)) {
                break;
            }

            const bool starts_int_function = is_current_token_kind(TokenKind::KwInt);
            const bool starts_void_function = is_current_token_kind(TokenKind::KwVoid);
            if (starts_int_function || starts_void_function) {
                break;
            }

            consume_current_token();
        }
    }

    size_t count_reported_errors() const {
        return diagnostics.get_all_diagnostics().size();
    }

    /*  收尾一条语句: 期间没报过错就要一个分号, 缺分号报错后同步.
        errors_before 是进这条语句前 diagnostics 里的报错条数, 用来判断本轮有没有报过错;
        已经报过错就直接同步, 不重复报缺少分号. */
    void finish_statement_with_semicolon(size_t errors_before) {
        if (count_reported_errors() > errors_before) {
            // 已经报过错就直接同步
            synchronize_statement_boundary();
        } else if (!expect_token_kind(TokenKind::Semicolon, "Lack of ';'")) {
            synchronize_statement_boundary();
        }
    }

    /*  解析一个函数定义: 返回类型 名字 ( 形参表 ) 语句块.
        返回类型不是 int 或 void 时按 int 处理, 名字缺失时留空, 两种情况都记报错.
        有错也返回一个 Func, 由调用方看 diagnostics 决定是否使用. */
    Func* parse_function_definition() {
        const Token& type_token = consume_current_token();
        auto* function = new Func;
        function->return_type = (type_token.kind == TokenKind::KwVoid ? Type::VOID : Type::INT);
        function->location = type_token.location;

        if (is_current_token_kind(TokenKind::Ident)) {
            const Token& name_token = consume_current_token();
            function->name = name_token.lexeme;
            function->location = name_token.location;
        } else {
            report_current_token_error("Lack of function name");
        }

        expect_token_kind(TokenKind::LParen, "Lack of '('");
        if (!is_current_token_kind(TokenKind::RParen)) {
            parse_parameter_list(function->parameters);
        }
        expect_token_kind(TokenKind::RParen, "Lack of ')'");
        function->body = parse_statement_block();
        return function;
    }

    /*  解析形参表并把每个形参追加到 parameters. 形参一律是 int 加名字, 逗号分隔.*/
    void parse_parameter_list(vector<Parameter>& parameters) {
        while (!is_current_token_kind(TokenKind::RParen) &&
               !is_current_token_kind(TokenKind::LBrace) &&
               !is_current_token_kind(TokenKind::Eof)) {
            if (!is_current_token_kind(TokenKind::KwInt)) {
                report_current_token_error("Lack of 'int'");
                while (!is_current_token_kind(TokenKind::Comma) &&
                       !is_current_token_kind(TokenKind::RParen) &&
                       !is_current_token_kind(TokenKind::LBrace) &&
                       !is_current_token_kind(TokenKind::Eof)) {
                    consume_current_token();
                }
                if (!consume_token_if_matches(TokenKind::Comma)) {
                    break;
                }
                continue;
            }

            consume_current_token();
            if (is_current_token_kind(TokenKind::Ident)) {
                const Token& name_token = consume_current_token();
                Parameter parameter;
                parameter.name = name_token.lexeme;
                parameter.location = name_token.location;
                parameters.push_back(parameter);
            } else {
                report_current_token_error("Lack of parameter name");
            }
            if (!consume_token_if_matches(TokenKind::Comma)) {
                break;
            }
        }
    }

    /*  解析一个语句块 { 语句* }, 返回 BLOCK 节点并记下 '}' 的位置.
        缺左花括号时报错并返回空块; 缺右花括号时报错, 用当前 Token 的位置填
        right_brace_location. */
    Statement* parse_statement_block() {
        if (!is_current_token_kind(TokenKind::LBrace)) {
            report_current_token_error("Lack of '{'");
            return create_statement_node(StatementKind::BLOCK, current_token().location);
        }

        const Token& open = consume_current_token();
        auto* block = create_statement_node(StatementKind::BLOCK, open.location);
        while (!is_current_token_kind(TokenKind::RBrace) &&
               !is_current_token_kind(TokenKind::Eof)) {
            size_t position_before = position;
            Statement* statement = parse_statement();
            if (statement) {
                block->statements.push_back(statement);
            }
            if (position == position_before && !is_current_token_kind(TokenKind::Eof)) {
                consume_current_token();
            }
        }

        if (is_current_token_kind(TokenKind::RBrace)) {
            block->right_brace_location = current_token().location;
            consume_current_token();
        } else {
            block->right_brace_location = current_token().location;
            report_current_token_error("Lack of '}'");
        }
        return block;
    }

    /*  解析一条语句, 按当前 Token 分派到对应子规则, 都不匹配时当表达式语句处理. */
    Statement* parse_statement() {
        if (is_current_token_kind(TokenKind::LBrace)) {
            return parse_statement_block();
        }
        if (is_current_token_kind(TokenKind::Semicolon)) {
            const Token& semicolon = consume_current_token();
            return create_statement_node(StatementKind::EMPTY, semicolon.location);
        }
        if (is_current_token_kind(TokenKind::KwInt) || is_current_token_kind(TokenKind::KwConst)) {
            return parse_variable_declaration();
        }
        if (is_current_token_kind(TokenKind::KwIf)) {
            return parse_if_statement();
        }
        if (is_current_token_kind(TokenKind::KwWhile)) {
            return parse_while_statement();
        }
        if (is_current_token_kind(TokenKind::KwBreak)) {
            return parse_break_or_continue(StatementKind::BREAK);
        }
        if (is_current_token_kind(TokenKind::KwContinue)) {
            return parse_break_or_continue(StatementKind::CONTINUE);
        }
        if (is_current_token_kind(TokenKind::KwReturn)) {
            return parse_return_statement();
        }
        if (is_current_token_kind(TokenKind::KwElse)) {
            // 多余的 else: 报错后把它后面那条语句解析完再丢掉, 否则花括号会配错对.
            const Token& keyword = consume_current_token();
            diagnostics.report_error(keyword.location, "unexpected 'else'");
            if (!is_current_token_kind(TokenKind::Semicolon) &&
                !is_current_token_kind(TokenKind::RBrace) &&
                !is_current_token_kind(TokenKind::Eof)) {
                parse_statement();
            }
            return create_statement_node(StatementKind::EMPTY, keyword.location);
        }
        if (is_current_token_kind(TokenKind::Ident) && peek_token(1).kind == TokenKind::Assign) {
            return parse_assignment_statement();
        }
        return parse_expression_statement();
    }

    /*  解析 break; 或 continue;, kind 指明是哪一种. 缺分号时报错并同步. */
    Statement* parse_break_or_continue(StatementKind kind) {
        const Token& keyword = consume_current_token();
        auto* statement = create_statement_node(kind, keyword.location);
        if (!expect_token_kind(TokenKind::Semicolon, "Lack of ';'")) {
            synchronize_statement_boundary();
        }
        return statement;
    }

    /*  解析 return [表达式]; . 分号紧跟 return 时返回值为空, 对应 void 函数. */
    Statement* parse_return_statement() {
        const Token& keyword = consume_current_token();
        auto* statement = create_statement_node(StatementKind::RETURN, keyword.location);
        size_t errors_before = count_reported_errors();
        if (!is_current_token_kind(TokenKind::Semicolon) &&
            !is_current_token_kind(TokenKind::RBrace) && !is_current_token_kind(TokenKind::Eof)) {
            statement->expression = parse_expression();
        }
        finish_statement_with_semicolon(errors_before);
        return statement;
    }

    /*  解析 [const] int 名字 [= 表达式]; . const 声明缺初值时报 Lack of '='. */
    Statement* parse_variable_declaration() {
        size_t errors_before = count_reported_errors();
        bool is_const = consume_token_if_matches(TokenKind::KwConst);
        expect_token_kind(TokenKind::KwInt, "Lack of 'int'");

        SourceLocation location = current_token().location;
        string name;
        if (is_current_token_kind(TokenKind::Ident)) {
            const Token& name_token = consume_current_token();
            name = name_token.lexeme;
            location = name_token.location;
        } else {
            report_current_token_error("Lack of identifier");
        }

        auto* statement = create_statement_node(StatementKind::DECL, location);
        statement->name = name;
        statement->is_const = is_const;
        if (consume_token_if_matches(TokenKind::Assign)) {
            statement->expression = parse_expression();
        } else if (is_const) {
            report_current_token_error("Lack of '='");
        }
        finish_statement_with_semicolon(errors_before);
        return statement;
    }

    /*  解析赋值语句 名字 = 表达式; . 调用方保证当前是标识符且下一个 Token 是 '='. */
    Statement* parse_assignment_statement() {
        const Token& name = consume_current_token();
        consume_current_token();
        auto* statement = create_statement_node(StatementKind::ASSIGN, name.location);
        statement->name = name.lexeme;
        size_t errors_before = count_reported_errors();
        statement->expression = parse_expression();
        finish_statement_with_semicolon(errors_before);
        return statement;
    }

    /*  解析 if ( 条件 ) 语句 [else 语句].
        条件不能为空, 右括号紧跟左括号时报 Lack of expression.
        else 就近归属, 由本函数先吃 then 再吃 else 保证. */
    Statement* parse_if_statement() {
        const Token& keyword = consume_current_token();
        auto* statement = create_statement_node(StatementKind::IF, keyword.location);
        bool parenthesis_found = expect_token_kind(TokenKind::LParen, "Lack of '('");
        if (parenthesis_found && is_current_token_kind(TokenKind::RParen)) {
            report_current_token_error("Lack of expression");
        } else if (!is_current_token_kind(TokenKind::RParen) &&
                   !is_current_token_kind(TokenKind::LBrace) &&
                   !is_current_token_kind(TokenKind::Eof)) {
            statement->condition = parse_expression();
        }
        expect_token_kind(TokenKind::RParen, "Lack of ')'");
        statement->then_branch = parse_statement();
        if (consume_token_if_matches(TokenKind::KwElse)) {
            statement->else_branch = parse_statement();
        }
        return statement;
    }

    /*  解析 while ( 条件 ) 语句.
        条件不能为空, 右括号紧跟左括号时报 Lack of expression.
        缺左括号时只报这一条, 不再补报缺右括号, 避免同一条语句连带报出假错误;
        恢复时只吃花括号块或同步到语句边界, 不把下一条语句当成循环体. */
    Statement* parse_while_statement() {
        const Token& keyword = consume_current_token();
        auto* statement = create_statement_node(StatementKind::WHILE, keyword.location);
        bool parenthesis_found = expect_token_kind(TokenKind::LParen, "Lack of '('");
        if (parenthesis_found && is_current_token_kind(TokenKind::RParen)) {
            report_current_token_error("Lack of expression");
        } else if (!is_current_token_kind(TokenKind::RParen) &&
                   !is_current_token_kind(TokenKind::LBrace) &&
                   !is_current_token_kind(TokenKind::Eof)) {
            statement->condition = parse_expression();
        }

        // 左括号丢了, 右括号的位置无从判断; 不补报, 直接进入恢复流程.
        if (parenthesis_found) {
            expect_token_kind(TokenKind::RParen, "Lack of ')'");
        }

        if (!parenthesis_found) {
            if (is_current_token_kind(TokenKind::LBrace)) {
                statement->body = parse_statement_block();
            } else {
                // 缺右括号时同步到语句边界, 用空体占位, 避免吃掉下一条语句.
                synchronize_statement_boundary();
                statement->body =
                    create_statement_node(StatementKind::EMPTY, current_token().location);
            }
            return statement;
        }

        statement->body = parse_statement();
        return statement;
    }

    /*  解析表达式语句, 即分号前面一个表达式. */
    Statement* parse_expression_statement() {
        auto* statement = create_statement_node(StatementKind::EXPR, current_token().location);
        size_t errors_before = count_reported_errors();
        statement->expression = parse_expression();
        finish_statement_with_semicolon(errors_before);
        return statement;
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
        Expression* left = parse_and_expression();
        while (left && is_current_token_kind(TokenKind::OrOr)) {
            const Token& operator_token = consume_current_token();
            Expression* right = parse_and_expression();
            if (!right) {
                break;
            }
            left =
                build_binary_expression(BinaryOperator::OR, operator_token.location, left, right);
        }
        return left;
    }

    Expression* parse_and_expression() {
        Expression* left = parse_relation_expression();
        while (left && is_current_token_kind(TokenKind::AndAnd)) {
            const Token& operator_token = consume_current_token();
            Expression* right = parse_relation_expression();
            if (!right) {
                break;
            }
            left =
                build_binary_expression(BinaryOperator::AND, operator_token.location, left, right);
        }
        return left;
    }

    Expression* parse_relation_expression() {
        Expression* left = parse_additive_expression();
        while (left) {
            BinaryOperator binary_operator;
            switch (current_token().kind) {
                case TokenKind::Lt: binary_operator = BinaryOperator::LT; break;
                case TokenKind::Gt: binary_operator = BinaryOperator::GT; break;
                case TokenKind::Le: binary_operator = BinaryOperator::LE; break;
                case TokenKind::Ge: binary_operator = BinaryOperator::GE; break;
                case TokenKind::Eq: binary_operator = BinaryOperator::EQ; break;
                case TokenKind::Ne: binary_operator = BinaryOperator::NE; break;
                default: return left;
            }
            const Token& operator_token = consume_current_token();
            Expression* right = parse_additive_expression();
            if (!right) {
                break;
            }
            left = build_binary_expression(binary_operator, operator_token.location, left, right);
        }
        return left;
    }

    Expression* parse_additive_expression() {
        Expression* left = parse_multiplicative_expression();
        while (left && (is_current_token_kind(TokenKind::Plus) ||
                        is_current_token_kind(TokenKind::Minus))) {
            const Token& operator_token = consume_current_token();
            BinaryOperator binary_operator =
                operator_token.kind == TokenKind::Plus ? BinaryOperator::ADD : BinaryOperator::SUB;
            Expression* right = parse_multiplicative_expression();
            if (!right) {
                break;
            }
            left = build_binary_expression(binary_operator, operator_token.location, left, right);
        }
        return left;
    }

    bool is_multiplicative_operator() const {
        const bool is_star = is_current_token_kind(TokenKind::Star);
        const bool is_slash = is_current_token_kind(TokenKind::Slash);
        const bool is_percent = is_current_token_kind(TokenKind::Percent);
        return is_star || is_slash || is_percent;
    }

    Expression* parse_multiplicative_expression() {
        Expression* left = parse_unary_expression();
        while (left && is_multiplicative_operator()) {
            const Token& operator_token = consume_current_token();
            BinaryOperator binary_operator = BinaryOperator::MUL;
            if (operator_token.kind == TokenKind::Slash) {
                binary_operator = BinaryOperator::DIV;
            }
            if (operator_token.kind == TokenKind::Percent) {
                binary_operator = BinaryOperator::MOD;
            }
            Expression* right = parse_unary_expression();
            if (!right) {
                break;
            }
            left = build_binary_expression(binary_operator, operator_token.location, left, right);
        }
        return left;
    }

    Expression* parse_unary_expression() {
        if (is_current_token_kind(TokenKind::Plus) || is_current_token_kind(TokenKind::Minus) ||
            is_current_token_kind(TokenKind::Not)) {
            const Token& operator_token = consume_current_token();
            Expression* operand = parse_unary_expression();
            if (!operand) {
                return nullptr;
            }

            auto* expression =
                create_expression_node(ExpressionKind::UNARY, operator_token.location);
            if (operator_token.kind == TokenKind::Minus) {
                expression->unary_operator = UnaryOperator::MINUS;
            }
            if (operator_token.kind == TokenKind::Not) {
                expression->unary_operator = UnaryOperator::NOT;
            }
            expression->left_operand = operand;
            return expression;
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
        if (is_current_token_kind(TokenKind::IntConst)) {
            const Token& token = consume_current_token();
            auto* expression = create_expression_node(ExpressionKind::NUMBER, token.location);
            expression->value = token.value;
            return expression;
        }

        if (is_current_token_kind(TokenKind::Ident)) {
            const Token& name = consume_current_token();
            if (consume_token_if_matches(TokenKind::LParen)) {
                auto* expression = create_expression_node(ExpressionKind::CALL, name.location);
                expression->name = name.lexeme;
                if (!is_current_token_kind(TokenKind::RParen)) {
                    while (true) {
                        Expression* argument = parse_expression();
                        if (argument) {
                            expression->arguments.push_back(argument);
                        }
                        if (!consume_token_if_matches(TokenKind::Comma)) {
                            break;
                        }
                        if (is_current_token_kind(TokenKind::RParen) ||
                            is_current_token_kind(TokenKind::Eof)) {
                            report_current_token_error("Lack of expression");
                            break;
                        }
                    }
                }
                expect_token_kind(TokenKind::RParen, "Lack of ')'");
                return expression;
            }

            auto* expression = create_expression_node(ExpressionKind::VARIABLE, name.location);
            expression->name = name.lexeme;
            return expression;
        }

        if (consume_token_if_matches(TokenKind::LParen)) {
            Expression* expression = parse_expression();
            expect_token_kind(TokenKind::RParen, "Lack of ')'");
            return expression;
        }

        report_current_token_error("Lack of expression");
        return nullptr;
    }

    static Expression* build_binary_expression(BinaryOperator binary_operator,
                                               SourceLocation location, Expression* left_operand,
                                               Expression* right_operand) {
        auto* expression = create_expression_node(ExpressionKind::BINARY, location);
        expression->binary_operator = binary_operator;
        expression->left_operand = left_operand;
        expression->right_operand = right_operand;
        return expression;
    }
};

const char* unary_operator_name(UnaryOperator unary_operator) {
    switch (unary_operator) {
        case UnaryOperator::PLUS: return "+";
        case UnaryOperator::MINUS: return "-";
        case UnaryOperator::NOT: return "!";
    }
    return "?";
}

const char* binary_operator_name(BinaryOperator binary_operator) {
    switch (binary_operator) {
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
string format_dump_location(SourceLocation location) {
    return "@" + to_string(location.line) + ":" + to_string(location.column);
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
    expression 为空时按 <null> 占位打印. */
void dump_expression_tree(const Expression* expression, ostream& out, int depth,
                          const string& prefix) {
    if (!expression) {
        print_dump_line(out, depth, prefix, "<null>");
        return;
    }

    string content;
    switch (expression->kind) {
        case ExpressionKind::NUMBER: content = "Number " + to_string(expression->value); break;
        case ExpressionKind::VARIABLE: content = "Variable " + expression->name; break;
        case ExpressionKind::UNARY:
            content = string("Unary ") + unary_operator_name(expression->unary_operator);
            break;
        case ExpressionKind::BINARY:
            content = string("Binary ") + binary_operator_name(expression->binary_operator);
            break;
        case ExpressionKind::CALL: content = "Call " + expression->name; break;
    }
    content += ' ' + format_dump_location(expression->location);
    print_dump_line(out, depth, prefix, content);

    // 各种类只递归自己有的子节点, 顺序与源码阅读顺序一致.
    switch (expression->kind) {
        case ExpressionKind::UNARY:
            dump_expression_tree(expression->left_operand, out, depth + 2, "");
            break;
        case ExpressionKind::BINARY:
            dump_expression_tree(expression->left_operand, out, depth + 2, "left: ");
            dump_expression_tree(expression->right_operand, out, depth + 2, "right: ");
            break;
        case ExpressionKind::CALL:
            for (size_t argument_index = 0; argument_index < expression->arguments.size();
                 ++argument_index) {
                dump_expression_tree(expression->arguments[argument_index], out, depth + 2,
                                     "arg" + to_string(argument_index) + ": ");
            }
            break;
        case ExpressionKind::NUMBER:
        case ExpressionKind::VARIABLE: break;
    }
}

/*  把语句缩进打印出来, 每下一层深度加 2, prefix 写父节点给的角色 (cond: 等).
    statement 为空时按 <null> 占位打印. */
void dump_statement_tree(const Statement* statement, ostream& out, int depth,
                         const string& prefix) {
    if (!statement) {
        print_dump_line(out, depth, prefix, "<null>");
        return;
    }

    string content;
    switch (statement->kind) {
        case StatementKind::BLOCK: content = "Block"; break;
        case StatementKind::EMPTY: content = "Empty"; break;
        case StatementKind::EXPR: content = "ExprStmt"; break;
        case StatementKind::ASSIGN: content = "Assign " + statement->name; break;
        case StatementKind::DECL:
            content = statement->is_const ? "Decl const int " : "Decl int ";
            content += statement->name;
            break;
        case StatementKind::IF: content = "If"; break;
        case StatementKind::WHILE: content = "While"; break;
        case StatementKind::BREAK: content = "Break"; break;
        case StatementKind::CONTINUE: content = "Continue"; break;
        case StatementKind::RETURN: content = "Return"; break;
    }
    content += ' ' + format_dump_location(statement->location);
    // Block 额外给出 '}' 的位置, "int 函数缺少返回" 按它报错.
    if (statement->kind == StatementKind::BLOCK) {
        content += " end=" + to_string(statement->right_brace_location.line) + ':' +
                   to_string(statement->right_brace_location.column);
    }
    print_dump_line(out, depth, prefix, content);

    switch (statement->kind) {
        case StatementKind::BLOCK:
            for (const Statement* child : statement->statements) {
                dump_statement_tree(child, out, depth + 2, "");
            }
            break;
        case StatementKind::EXPR:
        case StatementKind::ASSIGN:
        case StatementKind::DECL:
        case StatementKind::RETURN:
            // DECL 与 RETURN 的表达式可以为空, 为空时该节点自然没有子行.
            if (statement->expression) {
                dump_expression_tree(statement->expression, out, depth + 2, "");
            }
            break;
        case StatementKind::IF:
            dump_expression_tree(statement->condition, out, depth + 2, "cond: ");
            dump_statement_tree(statement->then_branch, out, depth + 2, "then: ");
            // 没有 else 时补一行占位, 与漏打 else 的情况明确区分.
            if (statement->else_branch) {
                dump_statement_tree(statement->else_branch, out, depth + 2, "else: ");
            } else {
                print_dump_line(out, depth + 2, "else: ", "<无>");
            }
            break;
        case StatementKind::WHILE:
            dump_expression_tree(statement->condition, out, depth + 2, "cond: ");
            dump_statement_tree(statement->body, out, depth + 2, "body: ");
            break;
        case StatementKind::EMPTY:
        case StatementKind::BREAK:
        case StatementKind::CONTINUE: break;
    }
}

} // namespace

Unit* parse_token_sequence(const vector<Token>& tokens, Diagnostics& diagnostics) {
    Parser parser(tokens, diagnostics);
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
    out << "Unit end=" << unit->end_location.line << ':' << unit->end_location.column << '\n';

    for (const Func* function : unit->functions) {
        // 函数行先写返回类型再写名字, 与源码的阅读顺序一致.
        string function_line = string("Func ") + type_name(function->return_type);
        function_line += ' ';
        function_line += function->name;
        function_line += ' ' + format_dump_location(function->location);
        print_dump_line(out, 0, "", function_line);

        for (const Parameter& parameter : function->parameters) {
            string parameter_line = string("Param int ") + parameter.name;
            parameter_line += ' ' + format_dump_location(parameter.location);
            print_dump_line(out, 2, "", parameter_line);
        }

        // 函数体一定是 Block, 形参与它共用最外层作用域.
        dump_statement_tree(function->body, out, 2, "");
    }
}

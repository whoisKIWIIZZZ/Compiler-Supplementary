/*  递归下降.*/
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
          · 当前是 int 或 void 时, 调 parse_function 读一个函数定义, 追加进 functions.
          · 否则报 Lack of function definition, 再调 sync_top 跳到下一个函数定义开头.
          · 用 before 记下本轮起点; 一轮下来位置没前进就强推一个 Token, 避免死循环.
          · 一个函数定义都没读到且还没报过错时, 补报一条 Lack of function definition.
          · 收尾把当前 Token 的位置写进 end_loc, 供语义分析报缺少 main.
        输出: 新建的 Unit. 有错也返回, 由调用方看 diags 决定是否使用. */
    Unit* parse_unit() {
        auto* unit = new Unit;
        while (!kind(TokKind::Eof)) {
            size_t before = pos;
            if (kind(TokKind::KwInt) || kind(TokKind::KwVoid)) {
                unit->funcs.push_back(parse_function());
            } else {
                error("Lack of function definition");
                sync_top();
            }
            if (pos == before && !kind(TokKind::Eof)) {
                consume();
            }
        }

        if (unit->funcs.empty() && !diags.has_errors()) {
            error("Lack of function definition");
        }

        unit->end_loc = cur().loc;
        return unit;
    }

  private:
    const vector<Token>& toks;
    Diagnostics& diags;
    size_t pos = 0;

    const Token& cur() const {
        return toks[pos];
    }

    const Token& peek(size_t n = 0) const {
        size_t i = pos + n;
        if (i >= toks.size()) {
            i = toks.size() - 1;
        }
        return toks[i];
    }

    bool kind(TokKind kind) const {
        return cur().kind == kind;
    }

    const Token& consume() {
        const Token& tok = cur();
        if (tok.kind != TokKind::Eof) {
            ++pos;
        }
        return tok;
    }

    bool match(TokKind k) {
        if (!kind(k)) {
            return false;
        }
        consume();
        return true;
    }

    void error(const string& message) {
        const Token& now = cur();
        diags.report_error(now.loc, message);
    }

    /*  期望当前 Token 是指定种类, 是就消费掉并返回 true.
        不是则记一条报错并返回 false 且不消费 Token */
    bool expect(TokKind kind, const string& message) {
        if (match(kind)) {
            return true;
        }
        error(message);
        return false;
    }

    /*  语句级同步: 跳过 Token 直到 ; } if while return 之前, 后四个留给外层继续处理.
        停在 ; 时顺手把分号消费掉, 让外层能接着解析下一条语句. */
    void sync() {
        while (true) {
            if (kind(TokKind::Eof)) {
                break;
            }

            const bool at_boundary = kind(TokKind::Semicolon) || kind(TokKind::RBrace) || kind(TokKind::KwIf) || kind(TokKind::KwWhile) || kind(TokKind::KwReturn);
            if (at_boundary) {
                break;
            }

            consume();
        }
        match(TokKind::Semicolon);
    }

    /*  顶层同步: 跳过 Token 直到 int、void 或 Eof, 即下一个函数定义的开头. */
    void sync_top() {
        while (true) {
            if (kind(TokKind::Eof)) {
                break;
            }

            const bool starts_int_function = kind(TokKind::KwInt);
            const bool starts_void_function = kind(TokKind::KwVoid);
            if (starts_int_function || starts_void_function) {
                break;
            }

            consume();
        }
    }

    size_t error_count() const {
        return diags.get_all_diagnostics().size();
    }

    /*  收尾一条语句: 期间没报过错就要一个分号, 缺分号报错后同步.
        before 是进这条语句前 diags 里的报错条数, 用来判断本轮有没有报过错;
        已经报过错就直接同步, 不重复报缺少分号. */
    void finish_statement(size_t before) {
        if (error_count() > before) {
            // 已经报过错就直接同步
            sync();
        } else if (!expect(TokKind::Semicolon, "Lack of ';'")) {
            sync();
        }
    }

    /*  解析一个函数定义: 返回类型 名字 ( 形参表 ) 语句块. */
    Func* parse_function() {
        const Token& type_tok = consume();
        auto* fn = new Func;
        fn->return_type = (type_tok.kind == TokKind::KwVoid ? Type::VOID : Type::INT); // 返回值类型
        fn->loc = type_tok.loc;

        if (kind(TokKind::Ident)) {
            const Token& name = consume();
            fn->name = name.lexeme;
            fn->loc = name.loc;
        } else {
            error("Lack of function name"); // 函数名。找不到就留空
        }

        expect(TokKind::LParen, "Lack of '('");
        if (!kind(TokKind::RParen)) {
            parse_params(fn->params); // 解析参数直到发现右括号
        }
        expect(TokKind::RParen, "Lack of ')'");
        fn->body = parse_state(); // Stmt
        return fn;
    }

    /*  解析形参表并把每个形参追加到 params. 形参是 int 加名字, 逗号分隔.*/
    void parse_params(vector<Parameter>& params) {
        while (!kind(TokKind::RParen) && !kind(TokKind::LBrace) && !kind(TokKind::Eof)) {
            if (!kind(TokKind::KwInt)) {
                error("Lack of 'int'");
                while (!kind(TokKind::Comma) && !kind(TokKind::RParen) && !kind(TokKind::LBrace) && !kind(TokKind::Eof)) {
                    consume(); // 遇到逗号说明坏参数结束了
                }
                if (!match(TokKind::Comma)) { // 遇到 )  {  EOF：整个参数列表结束了，break 退出
                    break;
                }
                continue;
            }

            consume();
            if (kind(TokKind::Ident)) {
                const Token& name = consume();
                Parameter param;
                param.name = name.lexeme;
                param.loc = name.loc;
                params.push_back(param);
            } else {
                error("Lack of parameter name");
            }
            if (!match(TokKind::Comma)) {
                break;
            } // 没有逗号，说明参数列表结束了
        }
    }

    /*  Block -> '{' Statement* '}'
        返回 BLOCK 节点并记下 '}' 的位置.
        缺左花括号时报错, 但仍把后面的语句读到 '}' 为止, 避免函数体被当成新的函数定义;
        缺右花括号时报错, 用当前 Token 的位置填 right_brace_loc. */
    Statement* parse_state() {
        bool has_open = kind(TokKind::LBrace);
        if (!has_open) {
            error("Lack of '{'");
        }

        SourceLoc block_loc = cur().loc;
        auto* block = create_statement_node(StatementKind::BLOCK, block_loc);
        if (has_open) {
            consume();
        }

        while (!kind(TokKind::RBrace) && !kind(TokKind::Eof)) {
            size_t before = pos;
            Statement* stmt = parse_statement();
            if (stmt) {
                block->stmts.push_back(stmt);
            }
            if (pos == before && !kind(TokKind::Eof)) {
                consume();
            }
        }

        if (kind(TokKind::RBrace)) {
            block->rbrace_loc = cur().loc;
            consume();
        } else {
            block->rbrace_loc = cur().loc;
            // 左括号本来就缺失时, 只报缺少左括号这一条, 不再补报缺少右括号.
            if (has_open) {
                error("Lack of '}'");
            }
        }
        return block;
    }

    /*  解析单个 Statement, 按当前 Token 分派到对应子规则, 都不匹配时当表达式语句处理. */
    Statement* parse_statement() {
        if (kind(TokKind::LBrace)) {
            return parse_state();
        }
        if (kind(TokKind::Semicolon)) { // 分号，空语句
            const Token& semi = consume();
            return create_statement_node(StatementKind::EMPTY, semi.loc);
        }
        if (kind(TokKind::KwInt) || kind(TokKind::KwConst)) {
            return parse_decl();
        }
        if (kind(TokKind::KwIf)) {
            return parse_if();
        }
        if (kind(TokKind::KwWhile)) {
            return parse_while();
        }
        if (kind(TokKind::KwBreak)) {
            return parse_loop_jump(StatementKind::BREAK);
        }
        if (kind(TokKind::KwContinue)) {
            return parse_loop_jump(StatementKind::CONTINUE);
        }
        if (kind(TokKind::KwReturn)) {
            return parse_return();
        }
        if (kind(TokKind::KwElse)) {
            // 多余的 else: 报错后把它后面那条语句解析完再丢掉, 否则花括号会配错对.
            const Token& keyword = consume();
            diags.report_error(keyword.loc, "unexpected 'else'");
            if (!kind(TokKind::Semicolon) && !kind(TokKind::RBrace) && !kind(TokKind::Eof)) {
                parse_statement();
            }
            return create_statement_node(StatementKind::EMPTY, keyword.loc);
        }
        if (kind(TokKind::Ident) && peek(1).kind == TokKind::Assign) {
            return parse_assign();
        }
        return parse_expr_stmt();
    }

    /*  解析 break; 或 continue;, kind 指明是哪一种. 缺分号时报错并同步. */
    Statement* parse_loop_jump(StatementKind kind) {
        const Token& keyword = consume();
        auto* stmt = create_statement_node(kind, keyword.loc);
        if (!expect(TokKind::Semicolon, "Lack of ';'")) {
            sync();
        }
        return stmt;
    }

    /*  解析 return [表达式]; . 分号紧跟 return 时返回值为空, 对应 void 函数. */
    Statement* parse_return() {
        const Token& keyword = consume();
        auto* stmt = create_statement_node(StatementKind::RETURN, keyword.loc);
        size_t before = error_count();
        if (!kind(TokKind::Semicolon) && !kind(TokKind::RBrace) && !kind(TokKind::Eof)) {
            stmt->expr = parse_expr();
        }
        finish_statement(before);
        return stmt;
    }

    /*  解析 [const] int 名字 [= 表达式]; . const 声明缺初值时报 Lack of '='. */
    Statement* parse_decl() {
        size_t before = error_count();
        bool is_const = match(TokKind::KwConst);
        expect(TokKind::KwInt, "Lack of 'int'");

        SourceLoc loc = cur().loc;
        string name;
        if (kind(TokKind::Ident)) {
            const Token& name_tok = consume();
            name = name_tok.lexeme;
            loc = name_tok.loc;
        } else {
            error("Lack of identifier");
        }

        auto* stmt = create_statement_node(StatementKind::DECL, loc);
        stmt->name = name;
        stmt->is_const = is_const;
        if (match(TokKind::Assign)) {
            stmt->expr = parse_expr();
        } else if (is_const) {
            error("Lack of '='");
        }
        finish_statement(before);
        return stmt;
    }

    /*  解析赋值语句 名字 = 表达式; . 调用方保证当前是标识符且下一个 Token 是 '='. */
    Statement* parse_assign() {
        const Token& name = consume();
        consume();
        auto* stmt = create_statement_node(StatementKind::ASSIGN, name.loc);
        stmt->name = name.lexeme;
        size_t before = error_count();
        stmt->expr = parse_expr();
        finish_statement(before);
        return stmt;
    }

    /*  解析 if ( 条件 ) 语句 [else 语句].
        条件不能为空, 右括号紧跟左括号时报 Lack of expression.
        else 就近归属, 由本函数先吃 then 再吃 else 保证. */
    Statement* parse_if() {
        const Token& keyword = consume();
        auto* stmt = create_statement_node(StatementKind::IF, keyword.loc);
        bool has_lparen = expect(TokKind::LParen, "Lack of '('");
        if (has_lparen && kind(TokKind::RParen)) {
            error("Lack of expression");
        } else if (!kind(TokKind::RParen) && !kind(TokKind::LBrace) && !kind(TokKind::Eof)) {
            stmt->cond = parse_expr();
        }
        expect(TokKind::RParen, "Lack of ')'");
        stmt->then_stmt = parse_statement();
        if (match(TokKind::KwElse)) {
            stmt->else_stmt = parse_statement();
        }
        return stmt;
    }

    /*  解析 while ( 条件 ) 语句.
        条件不能为空, 右括号紧跟左括号时报 Lack of expression.
        缺左括号时只报这一条, 不再补报缺右括号, 避免同一条语句连带报出假错误;
        恢复时只吃花括号块或同步到语句边界, 不把下一条语句当成循环体. */
    Statement* parse_while() {
        const Token& keyword = consume();
        auto* stmt = create_statement_node(StatementKind::WHILE, keyword.loc);
        bool has_lparen = expect(TokKind::LParen, "Lack of '('");
        if (has_lparen && kind(TokKind::RParen)) {
            error("Lack of expression");
        } else if (!kind(TokKind::RParen) && !kind(TokKind::LBrace) && !kind(TokKind::Eof)) {
            stmt->cond = parse_expr();
        }

        // 左括号丢了, 右括号的位置无从判断; 不补报, 直接进入恢复流程.
        if (has_lparen) {
            expect(TokKind::RParen, "Lack of ')'");
        }

        if (!has_lparen) {
            if (kind(TokKind::LBrace)) {
                stmt->body = parse_state();
            } else {
                // 缺右括号时同步到语句边界, 用空体占位, 避免吃掉下一条语句.
                sync();
                stmt->body = create_statement_node(StatementKind::EMPTY, cur().loc);
            }
            return stmt;
        }

        stmt->body = parse_statement();
        return stmt;
    }

    /*  解析表达式语句, 即分号前面一个表达式. */
    Statement* parse_expr_stmt() {
        auto* stmt = create_statement_node(StatementKind::EXPR, cur().loc);
        size_t before = error_count();
        stmt->expr = parse_expr();
        finish_statement(before);
        return stmt;
    }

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
    Expression* parse_expr() {
        return parse_or();
    }

    Expression* parse_or() {
        Expression* lhs = parse_and();
        while (lhs && kind(TokKind::OrOr)) {
            const Token& tok = consume();
            Expression* rhs = parse_and();
            if (!rhs) {
                break;
            }
            lhs = build_binary(BinaryOp::OR, tok.loc, lhs, rhs);
        }
        return lhs;
    }

    Expression* parse_and() {
        Expression* lhs = parse_rel();
        while (lhs && kind(TokKind::AndAnd)) {
            const Token& tok = consume();
            Expression* rhs = parse_rel();
            if (!rhs) {
                break;
            }
            lhs = build_binary(BinaryOp::AND, tok.loc, lhs, rhs);
        }
        return lhs;
    }

    Expression* parse_rel() {
        Expression* lhs = parse_add();
        while (lhs) {
            BinaryOp op;
            switch (cur().kind) {
                case TokKind::Lt: op = BinaryOp::LT; break;
                case TokKind::Gt: op = BinaryOp::GT; break;
                case TokKind::Le: op = BinaryOp::LE; break;
                case TokKind::Ge: op = BinaryOp::GE; break;
                case TokKind::Eq: op = BinaryOp::EQ; break;
                case TokKind::Ne: op = BinaryOp::NE; break;
                default: return lhs;
            }
            const Token& tok = consume();
            Expression* rhs = parse_add();
            if (!rhs) {
                break;
            }
            lhs = build_binary(op, tok.loc, lhs, rhs);
        }
        return lhs;
    }

    Expression* parse_add() {
        Expression* lhs = parse_mul();
        while (lhs && (kind(TokKind::Plus) || kind(TokKind::Minus))) {
            const Token& tok = consume();
            BinaryOp binary_op = tok.kind == TokKind::Plus ? BinaryOp::ADD : BinaryOp::SUB;
            Expression* rhs = parse_mul();
            if (!rhs) {
                break;
            }
            lhs = build_binary(binary_op, tok.loc, lhs, rhs);
        }
        return lhs;
    }

    bool is_mul_op() const {
        const bool is_star = kind(TokKind::Star);
        const bool is_slash = kind(TokKind::Slash);
        const bool is_percent = kind(TokKind::Percent);
        return is_star || is_slash || is_percent;
    }

    Expression* parse_mul() {
        Expression* lhs = parse_unary();
        while (lhs && is_mul_op()) {
            const Token& tok = consume();
            BinaryOp binary_op = BinaryOp::MUL;
            if (tok.kind == TokKind::Slash) {
                binary_op = BinaryOp::DIV;
            }
            if (tok.kind == TokKind::Percent) {
                binary_op = BinaryOp::MOD;
            }
            Expression* rhs = parse_unary();
            if (!rhs) {
                break;
            }
            lhs = build_binary(binary_op, tok.loc, lhs, rhs);
        }
        return lhs;
    }

    Expression* parse_unary() {
        if (kind(TokKind::Plus) || kind(TokKind::Minus) || kind(TokKind::Not)) {
            const Token& tok = consume();
            Expression* operand = parse_unary();
            if (!operand) {
                return nullptr;
            }

            auto* expr = create_expression_node(ExpKind::UNARY, tok.loc);
            if (tok.kind == TokKind::Minus) {
                expr->unary_op = UnaryOp::MINUS;
            }
            if (tok.kind == TokKind::Not) {
                expr->unary_op = UnaryOp::NOT;
            }
            expr->lhs = operand;
            return expr;
        }
        return parse_prim();
    }

    /*  Parse Primary.
        输入: 当前 Token, 隐含在 Parser 的状态里.
        过程: 按当前 Token 分四种互斥情况.
          · 整数常量: 消费它, 产出 NUMBER 节点, value 取 Token 里已算好的数值.
          · 标识符后面跟左括号: 产出 CALL 节点, 走实参循环, 每个实参递归调 parse_expr;
            逗号后面直接是右括号或 Eof 时报 Lack of expression 并跳出循环.
          · 标识符后面跟其他: 产出 VARIABLE 节点.
          · 左括号: 递归调 parse_expr, 再要一个右括号.
          · 都不是: 报 Lack of expression.
        输出: 表达式节点. 最后一种情况返回 nullptr, 调用方遇空就停止向上构造. */
    Expression* parse_prim() {
        if (kind(TokKind::IntConst)) { // 整数常量
            const Token& tok = consume();
            auto* expr = create_expression_node(ExpKind::NUMBER, tok.loc);
            expr->value = tok.value;
            return expr;
        }

        if (kind(TokKind::Ident)) { // 标志符
            const Token& name = consume();
            if (match(TokKind::LParen)) { // 如果有(就是函数调用
                auto* expr = create_expression_node(ExpKind::CALL, name.loc);
                expr->name = name.lexeme;
                if (!kind(TokKind::RParen)) {
                    while (true) {
                        Expression* arg = parse_expr();
                        if (arg) {
                            expr->args.push_back(arg);
                        }
                        if (!match(TokKind::Comma)) {
                            break;
                        }
                        if (kind(TokKind::RParen) || kind(TokKind::Eof)) {
                            error("Lack of expression");
                            break;
                        }
                    }
                }
                expect(TokKind::RParen, "Lack of ')'");
                return expr;
            }

            auto* expr = create_expression_node(ExpKind::VARIABLE, name.loc); // 否则是变量
            expr->name = name.lexeme;
            return expr;
        }

        if (match(TokKind::LParen)) { // 如果是(那就是一个新的expr
            Expression* expr = parse_expr();
            expect(TokKind::RParen, "Lack of ')'");
            return expr;
        }

        error("Lack of expression");
        return nullptr;
    }

    static Expression* build_binary(BinaryOp op, SourceLoc loc, Expression* lhs, Expression* rhs) {
        auto* expr = create_expression_node(ExpKind::BINARY, loc);
        expr->binary_op = op;
        expr->lhs = lhs;
        expr->rhs = rhs;
        return expr;
    }
};

const char* unary_op_name(UnaryOp op) {
    switch (op) {
        case UnaryOp::PLUS: return "+";
        case UnaryOp::MINUS: return "-";
        case UnaryOp::NOT: return "!";
    }
    return "?";
}

const char* binary_op_name(BinaryOp op) {
    switch (op) {
        case BinaryOp::ADD: return "+";
        case BinaryOp::SUB: return "-";
        case BinaryOp::MUL: return "*";
        case BinaryOp::DIV: return "/";
        case BinaryOp::MOD: return "%";
        case BinaryOp::LT: return "<";
        case BinaryOp::GT: return ">";
        case BinaryOp::LE: return "<=";
        case BinaryOp::GE: return ">=";
        case BinaryOp::EQ: return "==";
        case BinaryOp::NE: return "!=";
        case BinaryOp::AND: return "&&";
        case BinaryOp::OR: return "||";
    }
    return "?";
}

// 以下是调试dump.
/* 把一行节点连同缩进与角色前缀写出去, depth 直接按空格数计, 子层加 2. */
void print_dump_line(ostream& out, int depth, const string& prefix, const string& content) {
    out << string(depth, ' ') << prefix << content << '\n';
}

/* 位置统一写成 @行:列, 与报错输出一致, 行列号都从 1 起. */
string format_dump_location(SourceLoc loc) {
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
        case ExpKind::NUMBER: content = "Number " + to_string(expr->value); break;
        case ExpKind::VARIABLE: content = "Variable " + expr->name; break;
        case ExpKind::UNARY: content = string("Unary ") + unary_op_name(expr->unary_op); break;
        case ExpKind::BINARY: content = string("Binary ") + binary_op_name(expr->binary_op); break;
        case ExpKind::CALL: content = "Call " + expr->name; break;
    }
    content += ' ' + format_dump_location(expr->loc);
    print_dump_line(out, depth, prefix, content);

    // 各种类只递归自己有的子节点, 顺序与源码阅读顺序一致.
    switch (expr->kind) {
        case ExpKind::UNARY: dump_expression_tree(expr->lhs, out, depth + 2, ""); break;
        case ExpKind::BINARY:
            dump_expression_tree(expr->lhs, out, depth + 2, "left: ");
            dump_expression_tree(expr->rhs, out, depth + 2, "right: ");
            break;
        case ExpKind::CALL:
            for (size_t i = 0; i < expr->args.size(); ++i) {
                dump_expression_tree(expr->args[i], out, depth + 2, "arg" + to_string(i) + ": ");
            }
            break;
        case ExpKind::NUMBER:
        case ExpKind::VARIABLE: break;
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
        content += " end=" + to_string(stmt->rbrace_loc.line) + ':' + to_string(stmt->rbrace_loc.column);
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
                print_dump_line(out, depth + 2, "else: ", "<empty>");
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

} // namespace

Unit* parse_token_sequence(const vector<Token>& tokens, Diagnostics& diags) {
    Parser parser(tokens, diags);
    return parser.parse_unit();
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

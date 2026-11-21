#include "headers/parser.h"

#include <ostream>
#include <string>
#include <vector>

using namespace std;

Parser::Parser(const vector<Token>& toks, Diagnostics& diags) : toks(toks), diags(diags) {}

/*=====================工具函数====================*/
const Token& Parser::cur() const {
    return toks[pos];
}

const Token& Parser::peek(size_t n) const {
    size_t i = pos + n;
    if (i >= toks.size()) {
        i = toks.size() - 1;
    }
    return toks[i];
}

bool Parser::kind(TokKind kind) const {
    return cur().kind == kind;
}

const Token& Parser::consume() {
    const Token& tok = cur();
    if (tok.kind != TokKind::Eof) {
        ++pos;
    }
    return tok;
}

bool Parser::match(TokKind k) {
    if (!kind(k)) {
        return false;
    }
    consume();
    return true;
}

bool Parser::expect(TokKind kind, const string& message) {
    if (match(kind)) {
        return true;
    }
    error(message);
    return false;
}

void Parser::sync() {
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

void Parser::sync_top() {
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

void Parser::error(const string& message) {
    const Token& now = cur();
    diags.report_error(now.loc, message);
}

size_t Parser::error_count() const {
    return diags.get_all_diagnostics().size();
}

void Parser::finish_statement(size_t before) {
    if (error_count() > before) {
        // 已经报过错就直接同步
        sync();
    } else if (!expect(TokKind::Semicolon, "Lack of ';'")) {
        sync();
    }
}

/*=====================解析语句====================*/
Unit* Parser::parse_unit() {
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

Func* Parser::parse_function() {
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

void Parser::parse_params(vector<Parameter>& params) {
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

Statement* Parser::parse_state() {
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

Statement* Parser::parse_statement() {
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

Statement* Parser::parse_loop_jump(StatementKind kind) {
    const Token& keyword = consume();
    auto* stmt = create_statement_node(kind, keyword.loc);
    if (!expect(TokKind::Semicolon, "Lack of ';'")) {
        sync();
    }
    return stmt;
}

Statement* Parser::parse_return() {
    const Token& keyword = consume();
    auto* stmt = create_statement_node(StatementKind::RETURN, keyword.loc);
    size_t before = error_count();
    if (!kind(TokKind::Semicolon) && !kind(TokKind::RBrace) && !kind(TokKind::Eof)) {
        stmt->expr = parse_expr();
    }
    finish_statement(before);
    return stmt;
}

Statement* Parser::parse_decl() {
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

Statement* Parser::parse_assign() {
    const Token& name = consume();
    consume();
    auto* stmt = create_statement_node(StatementKind::ASSIGN, name.loc);
    stmt->name = name.lexeme;
    size_t before = error_count();
    stmt->expr = parse_expr();
    finish_statement(before);
    return stmt;
}

Statement* Parser::parse_if() {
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

Statement* Parser::parse_while() {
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

/*=====================解析表达式====================*/
Statement* Parser::parse_expr_stmt() {
    auto* stmt = create_statement_node(StatementKind::EXPR, cur().loc);
    size_t before = error_count();
    stmt->expr = parse_expr();
    finish_statement(before);
    return stmt;
}

Expression* Parser::parse_expr() {
    return parse_or();
}

Expression* Parser::parse_or() {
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

Expression* Parser::parse_and() {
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

Expression* Parser::parse_rel() {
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

Expression* Parser::parse_add() {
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

bool Parser::is_mul_op() const {
    const bool is_star = kind(TokKind::Star);
    const bool is_slash = kind(TokKind::Slash);
    const bool is_percent = kind(TokKind::Percent);
    return is_star || is_slash || is_percent;
}

Expression* Parser::parse_mul() {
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

Expression* Parser::parse_unary() {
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

Expression* Parser::parse_prim() {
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

Expression* Parser::build_binary(BinaryOp op, SourceLoc loc, Expression* lhs, Expression* rhs) {
    auto* expr = create_expression_node(ExpKind::BINARY, loc);
    expr->binary_op = op;
    expr->lhs = lhs;
    expr->rhs = rhs;
    return expr;
}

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

/*=====================可视化函数====================*/
void print_dump_line(ostream& out, int depth, const string& prefix, const string& content) {
    out << string(depth, ' ') << prefix << content << '\n';
}

string format_dump_location(SourceLoc loc) {
    return "@" + to_string(loc.line) + ":" + to_string(loc.column);
}

const char* type_name(Type type) {
    switch (type) {
        case Type::INT: return "int";
        case Type::VOID: return "void";
    }
    return "?";
}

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

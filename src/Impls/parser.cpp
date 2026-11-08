/*  语法分析: 递归下降, 把 Token 序列组成 AST.
    出错时不停下来, 而是报一条错后用 panic-mode 同步到可以继续的位置, 尽量把全部错误报完.
    同步集合有两个: sync 停在语句边界, 给语句内部用; sync_top 停在函数定义开头, 给顶层用.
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
    Parser(const vector<Token>& tokens, Diagnostics& diags) : toks(tokens), diags(diags) {}

    /*  解析整个编译单元, 循环读取函数定义直到 Eof.
        不是 int 或 void 开头时报 Lack of function definition 并同步到下一个函数定义.
        用 before 记下本轮开始的位置, 一轮下来没前进就强推一个 Token, 避免死循环. */
    CompUnit* parse_unit() {
        auto* unit = new CompUnit;
        while (!at(TokenKind::Eof)) {
            size_t before = pos;
            if (at(TokenKind::KwInt) || at(TokenKind::KwVoid)) {
                unit->funcs.push_back(parse_func());
            } else {
                error("Lack of function definition");
                sync_top();
            }
            if (pos == before && !at(TokenKind::Eof)) advance();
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
        if (i >= toks.size()) i = toks.size() - 1;
        return toks[i];
    }

    bool at(TokenKind kind) const {
        return cur().kind == kind;
    }

    const Token& advance() {
        const Token& tok = cur();
        if (tok.kind != TokenKind::Eof) ++pos;
        return tok;
    }

    bool match(TokenKind kind) {
        if (!at(kind)) return false;
        advance();
        return true;
    }

    void error(const string& message) {
        auto now = cur();
        diags.error(now.loc, message);
    }

    /*  期望当前 Token 是指定种类, 是就消费掉并返回 true.
        不是则记一条报错并返回 false, 不消费 Token, 要不要同步由调用方决定. */
    bool expect(TokenKind kind, const string& message) {
        if (match(kind)) return true;
        error(message);
        return false;
    }

    /*  语句级同步: 跳过 Token 直到 ; } if while return 之前, 后四个留给外层继续处理.
        停在 ; 时顺手把分号消费掉, 让外层能接着解析下一条语句. */
    void sync() {
        while (!at(TokenKind::Eof) && !at(TokenKind::Semicolon) && !at(TokenKind::RBrace) &&
               !at(TokenKind::KwIf) && !at(TokenKind::KwWhile) && !at(TokenKind::KwReturn)) {
            advance();
        }
        match(TokenKind::Semicolon);
    }

    /*  顶层同步: 跳过 Token 直到 int、void 或 Eof, 即下一个函数定义的开头. */
    void sync_top() {
        while (!at(TokenKind::Eof) && !at(TokenKind::KwInt) && !at(TokenKind::KwVoid)) {
            advance();
        }
    }

    size_t error_count() const {
        return diags.all().size();
    }

    /*  收尾一条语句: 期间没报过错就要一个分号, 缺分号报错后同步.
        before 是进这条语句前 diags 里的报错条数, 用来判断本轮有没有报过错;
        已经报过错就直接同步, 不重复报缺少分号. */
    void finish_stmt(size_t before) {
        if (error_count() > before) {
            sync();
        } else if (!expect(TokenKind::Semicolon, "Lack of ';'")) {
            sync();
        }
    }

    /*  解析一个函数定义: 返回类型 名字 ( 形参表 ) 语句块.
        返回类型不是 int 或 void 时按 int 处理, 名字缺失时留空, 两种情况都记报错.
        有错也返回一个 FuncDef, 由调用方看 diags 决定是否使用. */
    FuncDef* parse_func() {
        const Token& type_tok = advance();
        auto* fn = new FuncDef;
        fn->return_type = type_tok.kind == TokenKind::KwVoid ? Type::VOID : Type::INT;
        fn->loc = type_tok.loc;

        if (at(TokenKind::Ident)) {
            const Token& name = advance();
            fn->name = name.lexeme;
            fn->loc = name.loc;
        } else {
            error("Lack of function name");
        }

        expect(TokenKind::LParen, "Lack of '('");
        if (!at(TokenKind::RParen)) parse_params(fn->params);
        expect(TokenKind::RParen, "Lack of ')'");
        fn->body = parse_block();
        return fn;
    }

    /*  解析形参表并把每个形参追加到 params. 形参一律是 int 加名字, 逗号分隔.
        调用方保证左括号已消费; 本函数停在 ')' 之前, 不消费它. */
    void parse_params(vector<Param>& params) {
        while (!at(TokenKind::RParen) && !at(TokenKind::LBrace) && !at(TokenKind::Eof)) {
            if (!at(TokenKind::KwInt)) {
                error("Lack of 'int'");
                while (!at(TokenKind::Comma) && !at(TokenKind::RParen) && !at(TokenKind::LBrace) &&
                       !at(TokenKind::Eof)) {
                    advance();
                }
                if (!match(TokenKind::Comma)) break;
                continue;
            }

            advance();  // int
            if (at(TokenKind::Ident)) {
                const Token& name = advance();
                Param param;
                param.name = name.lexeme;
                param.loc = name.loc;
                params.push_back(param);
            } else {
                error("Lack of parameter name");
            }
            if (!match(TokenKind::Comma)) break;
        }
    }

    /*  解析一个语句块 { 语句* }, 返回 BLOCK 节点并记下 '}' 的位置.
        缺左花括号时报错并返回空块; 缺右花括号时报错, 用当前 Token 的位置填 rbrace_loc. */
    Stmt* parse_block() {
        if (!at(TokenKind::LBrace)) {
            error("Lack of '{'");
            return new_stmt(StmtKind::BLOCK, cur().loc);
        }

        const Token& open = advance();
        auto* block = new_stmt(StmtKind::BLOCK, open.loc);
        while (!at(TokenKind::RBrace) && !at(TokenKind::Eof)) {
            size_t before = pos;
            Stmt* stmt = parse_stmt();
            if (stmt) block->stmts.push_back(stmt);
            if (pos == before && !at(TokenKind::Eof)) advance();
        }

        if (at(TokenKind::RBrace)) {
            block->rbrace_loc = cur().loc;
            advance();
        } else {
            block->rbrace_loc = cur().loc;
            error("Lack of '}'");
        }
        return block;
    }

    /*  解析一条语句, 按当前 Token 分派到对应子规则, 都不匹配时当表达式语句处理. */
    Stmt* parse_stmt() {
        if (at(TokenKind::LBrace)) return parse_block();
        if (at(TokenKind::Semicolon)) {
            const Token& semi = advance();
            return new_stmt(StmtKind::EMPTY, semi.loc);
        }
        if (at(TokenKind::KwInt) || at(TokenKind::KwConst)) {
            return parse_decl();
        }
        if (at(TokenKind::KwIf)) return parse_if();
        if (at(TokenKind::KwWhile)) return parse_while();
        if (at(TokenKind::KwBreak)) {
            return parse_break_or_continue(StmtKind::BREAK);
        }
        if (at(TokenKind::KwContinue)) {
            return parse_break_or_continue(StmtKind::CONTINUE);
        }
        if (at(TokenKind::KwReturn)) return parse_return();
        if (at(TokenKind::KwElse)) {
            // 多余的 else: 报错后把它后面那条语句解析完再丢掉, 否则花括号会配错对.
            const Token& keyword = advance();
            diags.error(keyword.loc, "unexpected 'else'");
            if (!at(TokenKind::Semicolon) && !at(TokenKind::RBrace) && !at(TokenKind::Eof)) {
                parse_stmt();
            }
            return new_stmt(StmtKind::EMPTY, keyword.loc);
        }
        if (at(TokenKind::Ident) && peek(1).kind == TokenKind::Assign) {
            return parse_assign();
        }
        return parse_expr_stmt();
    }

    /*  解析 break; 或 continue;, kind 指明是哪一种. 缺分号时报错并同步. */
    Stmt* parse_break_or_continue(StmtKind kind) {
        const Token& keyword = advance();
        auto* stmt = new_stmt(kind, keyword.loc);
        if (!expect(TokenKind::Semicolon, "Lack of ';'")) sync();
        return stmt;
    }

    /*  解析 return [表达式]; . 分号紧跟 return 时返回值为空, 对应 void 函数. */
    Stmt* parse_return() {
        const Token& keyword = advance();
        auto* stmt = new_stmt(StmtKind::RETURN, keyword.loc);
        size_t before = error_count();
        if (!at(TokenKind::Semicolon) && !at(TokenKind::RBrace) && !at(TokenKind::Eof)) {
            stmt->expr = parse_expr();
        }
        finish_stmt(before);
        return stmt;
    }

    /*  解析 [const] int 名字 [= 表达式]; . const 声明缺初值时报 Lack of '='. */
    Stmt* parse_decl() {
        size_t before = error_count();
        bool is_const = match(TokenKind::KwConst);
        expect(TokenKind::KwInt, "Lack of 'int'");

        SourceLoc loc = cur().loc;
        string name;
        if (at(TokenKind::Ident)) {
            const Token& name_tok = advance();
            name = name_tok.lexeme;
            loc = name_tok.loc;
        } else {
            error("Lack of identifier");
        }

        auto* stmt = new_stmt(StmtKind::DECL, loc);
        stmt->name = name;
        stmt->is_const = is_const;
        if (match(TokenKind::Assign)) {
            stmt->expr = parse_expr();
        } else if (is_const) {
            error("Lack of '='");
        }
        finish_stmt(before);
        return stmt;
    }

    /*  解析赋值语句 名字 = 表达式; . 调用方保证当前是标识符且下一个 Token 是 '='. */
    Stmt* parse_assign() {
        const Token& name = advance();
        advance();  // '='
        auto* stmt = new_stmt(StmtKind::ASSIGN, name.loc);
        stmt->name = name.lexeme;
        size_t before = error_count();
        stmt->expr = parse_expr();
        finish_stmt(before);
        return stmt;
    }

    /*  解析 if ( 条件 ) 语句 [else 语句]. else 就近归属, 由本函数先吃 then 再吃 else 保证. */
    Stmt* parse_if() {
        const Token& keyword = advance();
        auto* stmt = new_stmt(StmtKind::IF, keyword.loc);
        expect(TokenKind::LParen, "Lack of '('");
        if (!at(TokenKind::RParen) && !at(TokenKind::LBrace) && !at(TokenKind::Eof)) {
            stmt->cond = parse_expr();
        }
        expect(TokenKind::RParen, "Lack of ')'");
        stmt->then_stmt = parse_stmt();
        if (match(TokenKind::KwElse)) stmt->else_stmt = parse_stmt();
        return stmt;
    }

    /*  解析 while ( 条件 ) 语句.
        缺左括号时条件不可信, 只吃花括号块或同步到语句边界, 不把下一条语句当成循环体. */
    Stmt* parse_while() {
        const Token& keyword = advance();
        auto* stmt = new_stmt(StmtKind::WHILE, keyword.loc);
        bool has_lparen = expect(TokenKind::LParen, "Lack of '('");
        if (!at(TokenKind::RParen) && !at(TokenKind::LBrace) && !at(TokenKind::Eof)) {
            stmt->cond = parse_expr();
        }
        expect(TokenKind::RParen, "Lack of ')'");

        // 左括号丢了, 条件表达式已经不可信; 同步到语句边界, 不把后面那条语句当成循环体.
        if (!has_lparen) {
            if (at(TokenKind::LBrace)) {
                stmt->body = parse_block();
            } else {
                sync();
                stmt->body = new_stmt(StmtKind::EMPTY, cur().loc);
            }
            return stmt;
        }

        stmt->body = parse_stmt();
        return stmt;
    }

    /*  解析表达式语句, 即分号前面一个表达式. */
    Stmt* parse_expr_stmt() {
        auto* stmt = new_stmt(StmtKind::EXPR, cur().loc);
        size_t before = error_count();
        stmt->expr = parse_expr();
        finish_stmt(before);
        return stmt;
    }

    /*  表达式入口, 按优先级分层调用 parse_or 到 parse_primary.
        每层把文法里的左递归改写成 while 循环, 循环里把已经解出的左操作数和新解出的
        右操作数并成一个新节点, 所以结合性自然向左. 文法见 headers/ast.h 文件头.
        每一层都可能返回 nullptr: 子表达式解析失败时直接返回空, 由调用方决定是否继续. */
    Expr* parse_expr() {
        return parse_or();
    }

    Expr* parse_or() {
        Expr* left = parse_and();
        while (left && at(TokenKind::OrOr)) {
            const Token& op = advance();
            Expr* right = parse_and();
            if (!right) break;
            left = make_binary(BinaryOp::OR, op.loc, left, right);
        }
        return left;
    }

    Expr* parse_and() {
        Expr* left = parse_rel();
        while (left && at(TokenKind::AndAnd)) {
            const Token& op = advance();
            Expr* right = parse_rel();
            if (!right) break;
            left = make_binary(BinaryOp::AND, op.loc, left, right);
        }
        return left;
    }

    Expr* parse_rel() {
        Expr* left = parse_add();
        while (left) {
            BinaryOp op;
            switch (cur().kind) {
                case TokenKind::Lt: op = BinaryOp::LT; break;
                case TokenKind::Gt: op = BinaryOp::GT; break;
                case TokenKind::Le: op = BinaryOp::LE; break;
                case TokenKind::Ge: op = BinaryOp::GE; break;
                case TokenKind::Eq: op = BinaryOp::EQ; break;
                case TokenKind::Ne: op = BinaryOp::NE; break;
                default: return left;
            }
            const Token& tok = advance();
            Expr* right = parse_add();
            if (!right) break;
            left = make_binary(op, tok.loc, left, right);
        }
        return left;
    }

    Expr* parse_add() {
        Expr* left = parse_mul();
        while (left && (at(TokenKind::Plus) || at(TokenKind::Minus))) {
            const Token& op = advance();
            BinaryOp binary_op = op.kind == TokenKind::Plus ? BinaryOp::ADD : BinaryOp::SUB;
            Expr* right = parse_mul();
            if (!right) break;
            left = make_binary(binary_op, op.loc, left, right);
        }
        return left;
    }

    Expr* parse_mul() {
        Expr* left = parse_unary();
        while (left && (at(TokenKind::Star) || at(TokenKind::Slash) || at(TokenKind::Percent))) {
            const Token& op = advance();
            BinaryOp binary_op = BinaryOp::MUL;
            if (op.kind == TokenKind::Slash) binary_op = BinaryOp::DIV;
            if (op.kind == TokenKind::Percent) binary_op = BinaryOp::MOD;
            Expr* right = parse_unary();
            if (!right) break;
            left = make_binary(binary_op, op.loc, left, right);
        }
        return left;
    }

    Expr* parse_unary() {
        if (at(TokenKind::Plus) || at(TokenKind::Minus) || at(TokenKind::Not)) {
            const Token& op = advance();
            Expr* operand = parse_unary();
            if (!operand) return nullptr;

            auto* expr = new_expr(ExprKind::UNARY, op.loc);
            if (op.kind == TokenKind::Minus) expr->unary_op = UnaryOp::MINUS;
            if (op.kind == TokenKind::Not) expr->unary_op = UnaryOp::NOT;
            expr->lhs = operand;
            return expr;
        }
        return parse_primary();
    }

    /*  基本表达式: 整数常量、变量引用、函数调用、带括号的表达式.
        都不匹配时报 Lack of expression 并返回 nullptr, 调用方遇空就停止向上构造. */
    Expr* parse_primary() {
        if (at(TokenKind::IntConst)) {
            const Token& tok = advance();
            auto* expr = new_expr(ExprKind::NUMBER, tok.loc);
            expr->value = tok.value;
            return expr;
        }

        if (at(TokenKind::Ident)) {
            const Token& name = advance();
            if (match(TokenKind::LParen)) {
                auto* expr = new_expr(ExprKind::CALL, name.loc);
                expr->name = name.lexeme;
                if (!at(TokenKind::RParen)) {
                    while (true) {
                        Expr* arg = parse_expr();
                        if (arg) expr->args.push_back(arg);
                        if (!match(TokenKind::Comma)) break;
                        if (at(TokenKind::RParen) || at(TokenKind::Eof)) {
                            error("Lack of expression");
                            break;
                        }
                    }
                }
                expect(TokenKind::RParen, "Lack of ')'");
                return expr;
            }

            auto* expr = new_expr(ExprKind::VARIABLE, name.loc);
            expr->name = name.lexeme;
            return expr;
        }

        if (match(TokenKind::LParen)) {
            Expr* expr = parse_expr();
            expect(TokenKind::RParen, "Lack of ')'");
            return expr;
        }

        error("Lack of expression");
        return nullptr;
    }

    static Expr* make_binary(BinaryOp op, SourceLoc loc, Expr* lhs, Expr* rhs) {
        auto* expr = new_expr(ExprKind::BINARY, loc);
        expr->binary_op = op;
        expr->lhs = lhs;
        expr->rhs = rhs;
        return expr;
    }
};

const char* unary_name(UnaryOp op) {
    switch (op) {
        case UnaryOp::PLUS: return "+";
        case UnaryOp::MINUS: return "-";
        case UnaryOp::NOT: return "!";
    }
    return "?";
}

const char* binary_name(BinaryOp op) {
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

void indent(ostream& out, int n) {
    out << string(n, ' ');
}

/*  把表达式缩进打印出来, 每下一层深度加 2. expr 为空时打印 <null> 占位. */
void dump_expr(const Expr* expr, ostream& out, int depth) {
    indent(out, depth);
    if (!expr) {
        out << "<null>\n";
        return;
    }

    switch (expr->kind) {
        case ExprKind::NUMBER: out << "Number(" << expr->value << ")\n"; break;
        case ExprKind::VARIABLE: out << "Variable(" << expr->name << ")\n"; break;
        case ExprKind::UNARY:
            out << "Unary(" << unary_name(expr->unary_op) << ")\n";
            dump_expr(expr->lhs, out, depth + 2);
            break;
        case ExprKind::BINARY:
            out << "Binary(" << binary_name(expr->binary_op) << ")\n";
            dump_expr(expr->lhs, out, depth + 2);
            dump_expr(expr->rhs, out, depth + 2);
            break;
        case ExprKind::CALL:
            out << "Call(" << expr->name << ")\n";
            for (const Expr* arg : expr->args) {
                dump_expr(arg, out, depth + 2);
            }
            break;
    }
}

/*  把语句缩进打印出来, 每下一层深度加 2. stmt 为空时打印 <null> 占位. */
void dump_stmt(const Stmt* stmt, ostream& out, int depth) {
    indent(out, depth);
    if (!stmt) {
        out << "<null>\n";
        return;
    }

    switch (stmt->kind) {
        case StmtKind::BLOCK:
            out << "Block {\n";
            for (const Stmt* child : stmt->stmts) {
                dump_stmt(child, out, depth + 2);
            }
            indent(out, depth);
            out << "}\n";
            break;
        case StmtKind::EMPTY: out << "Empty\n"; break;
        case StmtKind::EXPR:
            out << "ExprStmt\n";
            dump_expr(stmt->expr, out, depth + 2);
            break;
        case StmtKind::ASSIGN:
            out << "Assign(" << stmt->name << ")\n";
            dump_expr(stmt->expr, out, depth + 2);
            break;
        case StmtKind::DECL:
            out << "Decl(" << (stmt->is_const ? "const " : "") << stmt->name << ")\n";
            dump_expr(stmt->expr, out, depth + 2);
            break;
        case StmtKind::IF:
            out << "If\n";
            dump_expr(stmt->cond, out, depth + 2);
            dump_stmt(stmt->then_stmt, out, depth + 2);
            if (stmt->else_stmt) {
                indent(out, depth);
                out << "Else\n";
                dump_stmt(stmt->else_stmt, out, depth + 2);
            }
            break;
        case StmtKind::WHILE:
            out << "While\n";
            dump_expr(stmt->cond, out, depth + 2);
            dump_stmt(stmt->body, out, depth + 2);
            break;
        case StmtKind::BREAK: out << "Break\n"; break;
        case StmtKind::CONTINUE: out << "Continue\n"; break;
        case StmtKind::RETURN:
            out << "Return\n";
            if (stmt->expr) dump_expr(stmt->expr, out, depth + 2);
            break;
    }
}

}  // namespace

CompUnit* parse(const vector<Token>& tokens, Diagnostics& diags) {
    Parser parser(tokens, diags);
    return parser.parse_unit();
}

void dump(CompUnit* unit, ostream& out) {
    (void)unit;
    (void)out;
    // TODO("dump (part 2, Impls/parser.cpp)");
}

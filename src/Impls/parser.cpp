#include "headers/parser.h"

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

        const bool at_boundary = kind(TokKind::Semicolon) || kind(TokKind::RBrace) ||
                                 kind(TokKind::KwIf) || kind(TokKind::KwWhile) ||
                                 kind(TokKind::KwReturn) || at_type();
        if (at_boundary) {
            break;
        }

        consume();
    }
    match(TokKind::Semicolon);
}

bool Parser::at_type() const {
    switch (cur().kind) {
        case TokKind::KwInt:
        case TokKind::KwFloat:
        case TokKind::KwVoid:
        case TokKind::KwTensor:
        case TokKind::KwIndex: return true;
        default: return false;
    }
}

void Parser::sync_top() {
    while (!kind(TokKind::Eof)) {
        if (at_type() || kind(TokKind::KwLayer) || kind(TokKind::KwConst)) {
            return;
        }
        consume();
    }
}

void Parser::error(const string& message) {
    const Token& now = cur();
    diags.report_error(now.loc, message);
}

size_t Parser::error_count() const {
    return diags.error_count();
}

void Parser::finish_statement(size_t before) {
    if (error_count() > before) {
        // 已经报过错就直接同步
        sync();
    } else if (!expect(TokKind::Semicolon, "缺少 ';'")) {
        sync();
    }
}

/*=====================解析语句====================*/
// import/from/pub 是上下文关键字, 不占用已有程序的普通标识符.
Import Parser::parse_import() {
    Import imp;
    const Token& start = consume();
    imp.loc = start.loc;
    string raw = consume().lexeme;
    imp.path = raw.substr(1, raw.size() - 2);
    bool selective = start.lexeme == "from";
    string word = selective ? "import" : "as";
    if (cur().lexeme != word) {
        error("缺少 " + word);
        sync_top();
        return imp;
    }
    consume();
    SourceLoc loc;
    if (selective) {
        do {
            imp.names.push_back(parse_name("导入名", loc));
        } while (match(TokKind::Comma));
    } else {
        imp.alias = parse_name("模块别名", loc);
    }
    expect(TokKind::Semicolon, "导入语句缺少 ';'");
    return imp;
}

string Parser::parse_ref(const string& what, SourceLoc& loc) {
    string name = parse_name(what, loc);
    if (match(TokKind::Scope)) {
        SourceLoc member;
        name += "::" + parse_name("模块成员名", member);
    }
    return name;
}

Unit* Parser::parse_unit() {
    auto* unit = new Unit;
    while (!kind(TokKind::Eof)) {
        size_t before = pos;
        if ((cur().lexeme == "import" || cur().lexeme == "from") &&
            peek(1).kind == TokKind::StringConst) {
            unit->imports.push_back(parse_import());
            continue;
        }
        bool publish = cur().lexeme == "pub" && peek(1).kind != TokKind::Scope &&
                       !(peek(1).kind == TokKind::Ident && peek(2).kind == TokKind::LParen);
        if (publish) consume();
        if (kind(TokKind::KwConst)) {
            unit->consts.push_back(parse_decl());
            if (publish) unit->exports.insert(unit->consts.back()->name);
        } else if (kind(TokKind::KwLayer)) {
            unit->layers.push_back(parse_layer());
            if (publish) unit->exports.insert(unit->layers.back()->name);
        } else if (kind(TokKind::Ident)) {
            unit->instances.push_back(parse_instance());
            if (publish) unit->exports.insert(unit->instances.back()->name);
        } else if (at_type()) {
            unit->funcs.push_back(parse_function());
            if (publish) unit->exports.insert(unit->funcs.back()->name);
        } else if (kind(TokKind::KwParam)) {
            error("param 只能写在 layer 里");
            parse_weight();
        } else {
            error("这里应当是函数、layer、const 或层实例的定义");
            consume();
            sync_top();
        }
        if (pos == before && !kind(TokKind::Eof)) {
            consume();
        }
    }
    return unit;
}

string Parser::parse_name(const string& what, SourceLoc& loc) {
    loc = cur().loc;
    if (!kind(TokKind::Ident)) {
        error("缺少" + what);
        return "";
    }
    return consume().lexeme;
}

vector<Expression*> Parser::parse_list(TokKind close) {
    vector<Expression*> items;
    if (kind(close)) {
        return items;
    }

    while (true) {
        Expression* item = nullptr;
        if (close == TokKind::RBracket && kind(TokKind::Question)) {
            item = create_expression_node(ExpKind::UNKNOWN, consume().loc);
        } else {
            item = parse_expr();
        }
        if (!item) {
            break;
        }
        items.push_back(item);
        if (!match(TokKind::Comma)) {
            break;
        }
    }
    return items;
}

TypeSpec Parser::parse_type() {
    TypeSpec spec;
    spec.loc = cur().loc;
    switch (cur().kind) {
        case TokKind::KwInt: spec.kind = Type::INT; break;
        case TokKind::KwFloat: spec.kind = Type::FLOAT; break;
        case TokKind::KwTensor: spec.kind = Type::TENSOR; break;
        case TokKind::KwIndex: spec.kind = Type::INDEX; break;
        case TokKind::KwVoid: spec.kind = Type::VOID; break;
        default: error("缺少类型"); return spec;
    }
    consume();

    const bool tensor = spec.kind == Type::TENSOR || spec.kind == Type::INDEX;
    if (tensor && match(TokKind::LBracket)) {
        spec.shaped = true;
        spec.dims = parse_list(TokKind::RBracket);
        expect(TokKind::RBracket, "缺少 ']'");
    }
    return spec;
}

Layer* Parser::parse_layer() {
    consume();
    auto* layer = new Layer;
    layer->name = parse_name("层的名字", layer->loc);
    expect(TokKind::LParen, "缺少 '('");
    parse_params(layer->dims);
    expect(TokKind::RParen, "缺少 ')'");
    for (const Parameter& dim : layer->dims) {
        if (dim.spec.kind != Type::DIM) {
            diags.report_error(dim.loc, "layer 的参数只能是 dim");
        }
    }

    if (!expect(TokKind::LBrace, "缺少 '{'")) {
        sync_top();
        return layer;
    }
    while (!kind(TokKind::RBrace) && !kind(TokKind::Eof)) {
        size_t before = pos;
        if (kind(TokKind::KwParam)) {
            layer->weights.push_back(parse_weight());
        } else if (kind(TokKind::Ident)) {
            layer->instances.push_back(parse_instance());
        } else if (at_type()) {
            layer->methods.push_back(parse_function());
        } else {
            error("layer 里只能出现 param、层实例和 forward 函数");
            sync();
        }
        if (pos == before && !kind(TokKind::Eof)) {
            consume();
        }
    }
    expect(TokKind::RBrace, "缺少 '}'");
    return layer;
}

Weight* Parser::parse_weight() {
    size_t before = error_count();
    consume();
    auto* weight = new Weight;
    weight->spec = parse_type();
    weight->name = parse_name("权重的名字", weight->loc);
    if (match(TokKind::Assign)) {
        SourceLoc loc;
        weight->init = parse_name("初始化方式", loc);
        if (match(TokKind::LParen)) {
            weight->scale = parse_expr();
            expect(TokKind::RParen, "缺少 ')'");
        }
    }
    finish_statement(before);
    return weight;
}

Instance* Parser::parse_instance() {
    size_t before = error_count();
    auto* inst = new Instance;
    inst->layer = parse_ref("层的名字", inst->layer_loc);
    inst->name = parse_name("实例的名字", inst->loc);
    if (expect(TokKind::LParen, "缺少 '('")) {
        inst->args = parse_list(TokKind::RParen);
        expect(TokKind::RParen, "缺少 ')'");
    }
    finish_statement(before);
    return inst;
}

Func* Parser::parse_function() {
    auto* fn = new Func;
    fn->ret = parse_type();
    fn->name = parse_name("函数名", fn->loc);
    expect(TokKind::LParen, "缺少 '('");
    parse_params(fn->params);
    expect(TokKind::RParen, "缺少 ')'");
    fn->body = parse_state();
    return fn;
}

void Parser::parse_params(vector<Parameter>& params) {
    while (!kind(TokKind::RParen) && !kind(TokKind::LBrace) && !kind(TokKind::Eof)) {
        if (!kind(TokKind::KwDim) && !at_type()) {
            error("缺少参数类型");
            // 跳到下一个参数, 遇到右括号说明参数表结束了.
            while (!kind(TokKind::Comma) && !kind(TokKind::RParen) && !kind(TokKind::LBrace) &&
                   !kind(TokKind::Eof)) {
                consume();
            }
            if (!match(TokKind::Comma)) {
                break;
            }
            continue;
        }

        Parameter param;
        if (kind(TokKind::KwDim)) {
            param.spec.kind = Type::DIM;
            param.spec.loc = consume().loc;
        } else {
            param.spec = parse_type();
        }
        param.name = parse_name("参数名", param.loc);
        params.push_back(param);

        if (!match(TokKind::Comma)) {
            break;
        }
        if (kind(TokKind::RParen)) {
            error("逗号后面缺少参数");
        }
    }
}

Statement* Parser::parse_state() {
    bool has_open = kind(TokKind::LBrace);
    if (!has_open) {
        error("缺少 '{'");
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
            error("缺少 '}'");
        }
    }
    return block;
}

Statement* Parser::parse_statement() {
    if (kind(TokKind::LBrace)) {
        return parse_state();
    }
    if (kind(TokKind::Semicolon)) { // 分号, 空语句
        const Token& semi = consume();
        return create_statement_node(StatementKind::EMPTY, semi.loc);
    }
    if (at_type() || kind(TokKind::KwConst)) {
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
        diags.report_error(keyword.loc, "多余的 'else'");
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
    if (!expect(TokKind::Semicolon, "缺少 ';'")) {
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
    TypeSpec spec = parse_type();

    SourceLoc loc;
    string name = parse_name("变量名", loc);
    auto* stmt = create_statement_node(StatementKind::DECL, loc);
    stmt->name = name;
    stmt->spec = spec;
    stmt->is_const = is_const;
    if (expect(TokKind::Assign, "变量声明必须带初值, 缺少 '='")) {
        stmt->expr = parse_expr();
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
    bool has_lparen = expect(TokKind::LParen, "缺少 '('");
    if (has_lparen && kind(TokKind::RParen)) {
        error("缺少表达式");
    } else if (!kind(TokKind::RParen) && !kind(TokKind::LBrace) && !kind(TokKind::Eof)) {
        stmt->cond = parse_expr();
    }
    expect(TokKind::RParen, "缺少 ')'");
    stmt->then_stmt = parse_statement();
    if (match(TokKind::KwElse)) {
        stmt->else_stmt = parse_statement();
    }
    return stmt;
}

Statement* Parser::parse_while() {
    const Token& keyword = consume();
    auto* stmt = create_statement_node(StatementKind::WHILE, keyword.loc);
    bool has_lparen = expect(TokKind::LParen, "缺少 '('");
    if (has_lparen && kind(TokKind::RParen)) {
        error("缺少表达式");
    } else if (!kind(TokKind::RParen) && !kind(TokKind::LBrace) && !kind(TokKind::Eof)) {
        stmt->cond = parse_expr();
    }

    // 左括号丢了, 右括号的位置无从判断; 不补报, 直接进入恢复流程.
    if (has_lparen) {
        expect(TokKind::RParen, "缺少 ')'");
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
    const bool is_at = kind(TokKind::At);
    return is_star || is_slash || is_percent || is_at;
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
        if (tok.kind == TokKind::At) {
            binary_op = BinaryOp::MATMUL;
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
    if (kind(TokKind::IntConst)) {
        const Token& tok = consume();
        auto* expr = create_expression_node(ExpKind::NUMBER, tok.loc);
        expr->value = tok.value;
        return expr;
    }

    if (kind(TokKind::FloatConst)) {
        const Token& tok = consume();
        auto* expr = create_expression_node(ExpKind::REAL, tok.loc);
        expr->real = tok.real;
        expr->name = tok.lexeme;
        return expr;
    }

    if (kind(TokKind::StringConst)) {
        const Token& tok = consume();
        auto* expr = create_expression_node(ExpKind::TEXT, tok.loc);
        expr->name = tok.lexeme;
        return expr;
    }

    if (kind(TokKind::Ident)) {
        SourceLoc at;
        string ref = parse_ref("标识符", at);
        // 左公因子 ID: 后面跟左括号是调用, 否则是变量.
        if (match(TokKind::LParen)) {
            auto* expr = create_expression_node(ExpKind::CALL, at);
            expr->name = ref;
            expr->args = parse_list(TokKind::RParen);
            expect(TokKind::RParen, "缺少 ')'");
            return expr;
        }

        auto* expr = create_expression_node(ExpKind::VARIABLE, at);
        expr->name = ref;
        return expr;
    }

    if (kind(TokKind::LBracket)) {
        auto* expr = create_expression_node(ExpKind::SHAPE, consume().loc);
        expr->args = parse_list(TokKind::RBracket);
        expect(TokKind::RBracket, "缺少 ']'");
        return expr;
    }

    if (match(TokKind::LParen)) {
        Expression* expr = parse_expr();
        expect(TokKind::RParen, "缺少 ')'");
        return expr;
    }

    error("缺少表达式");
    return nullptr;
}

Expression* Parser::build_binary(BinaryOp op, SourceLoc loc, Expression* lhs, Expression* rhs) {
    auto* expr = create_expression_node(ExpKind::BINARY, loc);
    expr->binary_op = op;
    expr->lhs = lhs;
    expr->rhs = rhs;
    return expr;
}

Unit* parse_token_sequence(const vector<Token>& tokens, Diagnostics& diags) {
    Parser parser(tokens, diags);
    return parser.parse_unit();
}

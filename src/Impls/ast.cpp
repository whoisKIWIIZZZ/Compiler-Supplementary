#include "headers/ast.h"

Expression* create_expression_node(ExpKind kind, SourceLoc loc) {
    Expression* expr = new Expression;
    expr->kind = kind;
    expr->loc = loc;
    return expr;
}

Statement* create_statement_node(StatementKind kind, SourceLoc loc) {
    Statement* stmt = new Statement;
    stmt->kind = kind;
    stmt->loc = loc;
    return stmt;
}

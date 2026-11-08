#include "headers/ast.h"

Expr* new_expr(ExprKind kind, SourceLoc loc)
{
    Expr* expr = new Expr;
    expr->kind = kind;
    expr->loc = loc;
    return expr;
}

Stmt* new_stmt(StmtKind kind, SourceLoc loc)
{
    Stmt* stmt = new Stmt;
    stmt->kind = kind;
    stmt->loc = loc;
    return stmt;
}

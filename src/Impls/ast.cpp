#include "headers/ast.h"

/*  新建一个表达式节点. kind 与 loc 按参数写死, 其余字段保持默认值. 节点不释放. */
Expr* new_expr(ExprKind kind, SourceLoc loc) {
    Expr* expr = new Expr;
    expr->kind = kind;
    expr->loc = loc;
    return expr;
}

/*  新建一个语句节点. kind 与 loc 按参数写死, 其余字段保持默认值. 节点不释放. */
Stmt* new_stmt(StmtKind kind, SourceLoc loc) {
    Stmt* stmt = new Stmt;
    stmt->kind = kind;
    stmt->loc = loc;
    return stmt;
}

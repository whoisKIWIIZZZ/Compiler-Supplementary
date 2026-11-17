#include "headers/ast.h"

Expression* create_expression_node(ExpressionKind kind, SourceLocation location) {
    Expression* expression_node = new Expression;
    expression_node->kind = kind;
    expression_node->location = location;
    return expression_node;
}

Statement* create_statement_node(StatementKind kind, SourceLocation location) {
    Statement* statement_node = new Statement;
    statement_node->kind = kind;
    statement_node->location = location;
    return statement_node;
}

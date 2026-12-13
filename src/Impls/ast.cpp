#include "headers/ast.h"
using namespace std;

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

const char* type_name(Type type) {
    switch (type) {
        case Type::VOID: return "void";
        case Type::INT: return "int";
        case Type::FLOAT: return "float";
        case Type::TENSOR: return "Tensor";
        case Type::INDEX: return "Index";
        case Type::DIM: return "dim";
        case Type::STRING: return "字符串";
        case Type::SHAPE: return "形状列表";
        case Type::ERROR: return "<error>";
    }
    return "?";
}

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
        case BinaryOp::MATMUL: return "@";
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

/* 逗号连接一组表达式. */
string join_expressions(const vector<Expression*>& list) {
    string text;
    for (const Expression* item : list) {
        if (!text.empty()) {
            text += ", ";
        }
        text += format_expression(item);
    }
    return text;
}

string format_expression(const Expression* expr) {
    switch (expr->kind) {
        case ExpKind::NUMBER: return to_string(expr->value);
        case ExpKind::REAL:
        case ExpKind::TEXT:
        case ExpKind::VARIABLE: return expr->name;
        case ExpKind::UNARY:
            return string(unary_name(expr->unary_op)) + format_expression(expr->lhs);
        case ExpKind::BINARY: {
            string left = format_expression(expr->lhs);
            string right = format_expression(expr->rhs);
            return "(" + left + " " + binary_name(expr->binary_op) + " " + right + ")";
        }
        case ExpKind::CALL: return expr->name + "(" + join_expressions(expr->args) + ")";
        case ExpKind::SHAPE: return "[" + join_expressions(expr->args) + "]";
        case ExpKind::UNKNOWN: return "?";
    }
    return "?";
}

string format_spec(const TypeSpec& spec) {
    string text = type_name(spec.kind);
    if (spec.shaped) {
        text += "[" + join_expressions(spec.dims) + "]";
    }
    return text;
}

/* 写一行节点: 缩进 + 角色前缀 + 内容 + 位置. */
void dump_line(ostream& out, int depth, const string& content, SourceLoc loc) {
    out << string(depth, ' ') << content << " @" << loc.line << ':' << loc.column << '\n';
}

/* 递归打印表达式, role 是父节点给的角色, 如 "left: ". */
void dump_expression(const Expression* expr, ostream& out, int depth, const string& role) {
    switch (expr->kind) {
        case ExpKind::NUMBER:
            dump_line(out, depth, role + "Number " + to_string(expr->value), expr->loc);
            break;
        case ExpKind::REAL: dump_line(out, depth, role + "Real " + expr->name, expr->loc); break;
        case ExpKind::TEXT: dump_line(out, depth, role + "Text " + expr->name, expr->loc); break;
        case ExpKind::VARIABLE:
            dump_line(out, depth, role + "Variable " + expr->name, expr->loc);
            break;
        case ExpKind::UNKNOWN: dump_line(out, depth, role + "Unknown", expr->loc); break;
        case ExpKind::UNARY:
            dump_line(out, depth, role + "Unary " + unary_name(expr->unary_op), expr->loc);
            dump_expression(expr->lhs, out, depth + 2, "");
            break;
        case ExpKind::BINARY:
            dump_line(out, depth, role + "Binary " + binary_name(expr->binary_op), expr->loc);
            dump_expression(expr->lhs, out, depth + 2, "left: ");
            dump_expression(expr->rhs, out, depth + 2, "right: ");
            break;
        case ExpKind::CALL:
        case ExpKind::SHAPE: {
            string head = expr->kind == ExpKind::CALL ? "Call " + expr->name : "Shape";
            dump_line(out, depth, role + head, expr->loc);
            for (const Expression* arg : expr->args) {
                dump_expression(arg, out, depth + 2, "");
            }
            break;
        }
    }
}

void dump_statement(const Statement* stmt, ostream& out, int depth, const string& role) {
    switch (stmt->kind) {
        case StatementKind::BLOCK:
            dump_line(out, depth, role + "Block", stmt->loc);
            for (const Statement* child : stmt->stmts) {
                dump_statement(child, out, depth + 2, "");
            }
            break;
        case StatementKind::EMPTY: dump_line(out, depth, role + "Empty", stmt->loc); break;
        case StatementKind::EXPR:
            dump_line(out, depth, role + "ExprStmt", stmt->loc);
            dump_expression(stmt->expr, out, depth + 2, "");
            break;
        case StatementKind::ASSIGN:
            dump_line(out, depth, role + "Assign " + stmt->name, stmt->loc);
            dump_expression(stmt->expr, out, depth + 2, "");
            break;
        case StatementKind::DECL: {
            string head = stmt->is_const ? "Decl const " : "Decl ";
            dump_line(out, depth, role + head + format_spec(stmt->spec) + " " + stmt->name,
                      stmt->loc);
            dump_expression(stmt->expr, out, depth + 2, "");
            break;
        }
        case StatementKind::IF:
            dump_line(out, depth, role + "If", stmt->loc);
            dump_expression(stmt->cond, out, depth + 2, "cond: ");
            dump_statement(stmt->then_stmt, out, depth + 2, "then: ");
            if (stmt->else_stmt) {
                dump_statement(stmt->else_stmt, out, depth + 2, "else: ");
            }
            break;
        case StatementKind::WHILE:
            dump_line(out, depth, role + "While", stmt->loc);
            dump_expression(stmt->cond, out, depth + 2, "cond: ");
            dump_statement(stmt->body, out, depth + 2, "body: ");
            break;
        case StatementKind::BREAK: dump_line(out, depth, role + "Break", stmt->loc); break;
        case StatementKind::CONTINUE: dump_line(out, depth, role + "Continue", stmt->loc); break;
        case StatementKind::RETURN:
            dump_line(out, depth, role + "Return", stmt->loc);
            if (stmt->expr) {
                dump_expression(stmt->expr, out, depth + 2, "");
            }
            break;
    }
}

void dump_function(const Func* fn, ostream& out, int depth) {
    dump_line(out, depth, "Func " + format_spec(fn->ret) + " " + fn->name, fn->loc);
    for (const Parameter& param : fn->params) {
        dump_line(out, depth + 2, "Param " + format_spec(param.spec) + " " + param.name,
                  param.loc);
    }
    dump_statement(fn->body, out, depth + 2, "");
}

void dump_instance(const Instance* inst, ostream& out, int depth) {
    dump_line(out, depth,
              "Instance " + inst->layer + " " + inst->name + "(" + join_expressions(inst->args) +
                  ")",
              inst->loc);
}

void dump_syntax_tree(const Unit* unit, ostream& out) {
    out << "Unit\n";
    for (const Statement* stmt : unit->consts) {
        dump_statement(stmt, out, 2, "");
    }

    for (const Layer* layer : unit->layers) {
        dump_line(out, 2, "Layer " + layer->name, layer->loc);
        for (const Parameter& dim : layer->dims) {
            dump_line(out, 4, "Dim " + dim.name, dim.loc);
        }
        for (const Weight* weight : layer->weights) {
            dump_line(out, 4, "Weight " + format_spec(weight->spec) + " " + weight->name,
                      weight->loc);
        }
        for (const Instance* inst : layer->instances) {
            dump_instance(inst, out, 4);
        }
        for (const Func* fn : layer->methods) {
            dump_function(fn, out, 4);
        }
    }

    for (const Instance* inst : unit->instances) {
        dump_instance(inst, out, 2);
    }
    for (const Func* fn : unit->funcs) {
        dump_function(fn, out, 2);
    }
}

/* 语义检查使用作用域栈和结构化控制流出口集合, 不修改 AST. */
#include "headers/sema.h"

#include <cstdint>
#include <optional>
#include <set>
#include <unordered_map>

namespace {

enum class ValueType { INT, VOID, ERROR };

struct ExpressionInfo {
    ValueType type = ValueType::INT;
    std::optional<std::int64_t> constant_value;
};

struct Symbol {
    bool is_function = false;
    bool is_constant = false;
    Type type = Type::INT;
    std::size_t parameter_count = 0;
    SourceLocation location;
    std::optional<std::int64_t> value;
};

/* 出口集合保留循环跳转, 防止不可达 return 掩盖可达的 break. */
enum Flow { NEXT = 1, RETURN = 2, BREAK = 4, CONTINUE = 8 };

class SemanticChecker {
  public:
    explicit SemanticChecker(Diagnostics& diagnostics);
    void check_compilation_unit(CompilationUnit* unit);

  private:
    Diagnostics& diagnostics_;
    std::vector<std::unordered_map<std::string, Symbol>> scopes_;
    std::set<int> reported_lines_;
    Type return_type_ = Type::VOID;
    int loop_depth_ = 0;

    void report_error_once(SourceLocation location, const std::string& message);
    Symbol* lookup_symbol_in_scopes(const std::string& name);
    bool declare_symbol_in_scope(const std::string& name, const Symbol& symbol);
    ExpressionInfo check_expression(Expression* node);
    ExpressionInfo require_integer_type(Expression* node);
    int check_statement(Statement* node);
    int check_statement_block(Statement* node, bool enter_scope);
};

SemanticChecker::SemanticChecker(Diagnostics& diagnostics) : diagnostics_(diagnostics) {}

void SemanticChecker::report_error_once(SourceLocation location, const std::string& message) {
    // 同一行只记一条报错, 避免后续连锁错误刷屏.
    bool is_first_report = reported_lines_.insert(location.line).second;

    if (is_first_report) {
        diagnostics_.report_error(location, message);
    }
}

Symbol* SemanticChecker::lookup_symbol_in_scopes(const std::string& name) {
    for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope) {
        auto found = scope->find(name);

        if (found != scope->end()) {
            return &found->second;
        }
    }

    return nullptr;
}

bool SemanticChecker::declare_symbol_in_scope(const std::string& name, const Symbol& symbol) {
    // 先拿到当前的作用域, 看看里面有没有这个名字.
    auto& current_scope = scopes_.back();

    if (current_scope.find(name) != current_scope.end()) {
        // 找到了, 说明重复声明了.
        report_error_once(symbol.location, "duplicate declaration: " + name);
        return false;
    }

    // 没有找到, 说明是新变量, 那就插进去.
    current_scope.insert({name, symbol});

    return true;
}

/* 按源码顺序登记函数, 当前签名先于函数体入表, 因而允许自身递归. */
void SemanticChecker::check_compilation_unit(CompilationUnit* unit) {
    scopes_.emplace_back();
    declare_symbol_in_scope("getint", {true, false, Type::INT, 0, {}, {}});
    declare_symbol_in_scope("putint", {true, false, Type::VOID, 1, {}, {}});

    bool has_main = false;
    for (FunctionDefinition* function : unit->functions) {
        declare_symbol_in_scope(function->name, {true,
                                                 false,
                                                 function->return_type,
                                                 function->parameters.size(),
                                                 function->location,
                                                 {}});

        if (function->name == "main") {
            has_main = true;
            if (function->return_type != Type::INT || !function->parameters.empty()) {
                report_error_once(function->location, "main must have signature int main()");
            }
        }

        scopes_.emplace_back();
        for (const Parameter& parameter : function->parameters) {
            declare_symbol_in_scope(parameter.name,
                                    {false, false, Type::INT, 0, parameter.location, {}});
        }

        return_type_ = function->return_type;
        loop_depth_ = 0;
        int exits = check_statement_block(function->body, false);
        if (return_type_ == Type::INT && (exits & NEXT)) {
            report_error_once(function->body->right_brace_location,
                              "int function may exit without returning a value");
        }
        scopes_.pop_back();
    }

    if (!has_main) {
        report_error_once(unit->end_location, "missing main");
    }
}

ExpressionInfo SemanticChecker::require_integer_type(Expression* node) {
    ExpressionInfo result = check_expression(node);

    if (result.type == ValueType::VOID) {
        report_error_once(node->location, "void expression used as a value");
        result.type = ValueType::ERROR;
    }

    return result;
}

/* 表达式后序分析.

    输入: 完整 AST 的表达式节点.
    过程:
      · 最近绑定决定名称种类, 错误类型抑制后续连锁诊断.
      · 遍历全部实参和操作数, 独立错误仍继续收集.
      · 仅传播可证明且在 int 范围内的常量, 宿主计算使用 64 位整数.
    输出: 类型和可选常量值; 错误时返回 ERROR. */
ExpressionInfo SemanticChecker::check_expression(Expression* node) {
    if (!node) {
        return {ValueType::ERROR, {}};
    }

    if (node->kind == ExpressionKind::NUMBER) {
        return {ValueType::INT, node->value};
    }

    if (node->kind == ExpressionKind::VARIABLE || node->kind == ExpressionKind::CALL) {
        Symbol* symbol = lookup_symbol_in_scopes(node->name);
        bool valid = symbol && symbol->is_function == (node->kind == ExpressionKind::CALL);

        if (!valid) {
            report_error_once(node->location,
                              "undeclared name or wrong symbol kind: " + node->name);
        }

        if (node->kind == ExpressionKind::VARIABLE) {
            if (valid) {
                return {ValueType::INT, symbol->value};
            }
            return {ValueType::ERROR, {}};
        }

        bool arguments_valid = true;
        for (Expression* argument : node->arguments) {
            ExpressionInfo argument_info = check_expression(argument);
            if (argument_info.type == ValueType::VOID) {
                report_error_once(node->location, "argument must have type int");
            }
            if (argument_info.type != ValueType::INT) {
                arguments_valid = false;
            }
        }

        if (!valid) {
            return {ValueType::ERROR, {}};
        }
        if (node->arguments.size() != symbol->parameter_count) {
            report_error_once(node->location, "wrong argument count");
            arguments_valid = false;
        }
        if (!arguments_valid) {
            return {ValueType::ERROR, {}};
        }
        if (symbol->type == Type::INT) {
            return {ValueType::INT, {}};
        }
        return {ValueType::VOID, {}};
    }

    ExpressionInfo left = require_integer_type(node->left_operand);
    if (node->kind == ExpressionKind::UNARY) {
        if (left.constant_value) {
            if (node->unary_operator == UnaryOperator::MINUS) {
                *left.constant_value = -*left.constant_value;
            }
            if (node->unary_operator == UnaryOperator::NOT) {
                *left.constant_value = !*left.constant_value;
            }
        }
        if (left.constant_value &&
            (*left.constant_value < INT32_MIN || *left.constant_value > INT32_MAX)) {
            left.constant_value.reset();
        }
        return left;
    }

    ExpressionInfo right = require_integer_type(node->right_operand);
    if (left.type == ValueType::ERROR || right.type == ValueType::ERROR) {
        return {ValueType::ERROR, {}};
    }
    if ((node->binary_operator == BinaryOperator::DIV ||
         node->binary_operator == BinaryOperator::MOD) &&
        right.constant_value && *right.constant_value == 0) {
        report_error_once(node->location, "constant division or remainder by zero");
        return {ValueType::ERROR, {}};
    }
    if (left.constant_value && node->binary_operator == BinaryOperator::AND &&
        !*left.constant_value) {
        return {ValueType::INT, 0};
    }
    if (left.constant_value && node->binary_operator == BinaryOperator::OR &&
        *left.constant_value) {
        return {ValueType::INT, 1};
    }
    if (!left.constant_value || !right.constant_value) {
        return {};
    }

    std::int64_t left_value = *left.constant_value;
    std::int64_t right_value = *right.constant_value;
    std::int64_t value = 0;
    switch (node->binary_operator) {
        case BinaryOperator::ADD: value = left_value + right_value; break;
        case BinaryOperator::SUB: value = left_value - right_value; break;
        case BinaryOperator::MUL: value = left_value * right_value; break;
        case BinaryOperator::DIV: value = left_value / right_value; break;
        case BinaryOperator::MOD: value = left_value % right_value; break;
        case BinaryOperator::LT: value = left_value < right_value; break;
        case BinaryOperator::GT: value = left_value > right_value; break;
        case BinaryOperator::LE: value = left_value <= right_value; break;
        case BinaryOperator::GE: value = left_value >= right_value; break;
        case BinaryOperator::EQ: value = left_value == right_value; break;
        case BinaryOperator::NE: value = left_value != right_value; break;
        case BinaryOperator::AND: value = left_value && right_value; break;
        case BinaryOperator::OR: value = left_value || right_value; break;
    }
    if (value < INT32_MIN || value > INT32_MAX) {
        return {};
    }
    return {ValueType::INT, value};
}

/* enter_scope 仅在 block 内还有 {} 包裹的语句时为真, 目的是多开一个独立的作用域.
   例如 int f(int x) { { int x = 1; return x; } }. */
int SemanticChecker::check_statement_block(Statement* node, bool enter_scope) {
    if (enter_scope) {
        scopes_.emplace_back();
    }

    int exits = NEXT;
    for (Statement* child : node->statements) {
        int child_exits = check_statement(child);
        if (exits & NEXT) {
            exits = (exits & ~NEXT) | child_exits;
        }
    }

    if (enter_scope) {
        scopes_.pop_back();
    }

    return exits;
}

/* 结构化控制流分析.

    输入: 语句节点及当前函数、循环上下文.
    过程:
      · 声明和表达式检查更新符号信息, 块管理作用域生命周期.
      · 分支合并可达出口, 可证明的条件只保留对应路径.
      · 循环消费自身的 break 与 continue, return 继续向函数传播.
    输出: NEXT、RETURN、BREAK、CONTINUE 的出口集合. */
int SemanticChecker::check_statement(Statement* node) {
    switch (node->kind) {
        case StatementKind::BLOCK: return check_statement_block(node, true);
        case StatementKind::EMPTY: return NEXT;
        case StatementKind::EXPR: {
            check_expression(node->expression);
            return NEXT;
        }
        case StatementKind::DECL: {
            // int x [= 1];
            bool inserted = declare_symbol_in_scope(
                node->name, {false, node->is_const, Type::INT, 0, node->location, {}});

            if (node->is_const && !node->expression) {
                report_error_once(node->location, "const requires initializer");
            }

            if (node->expression) {
                // 递归检查初值表达式, 让 int x = 1 + 2; 这类写法也能折叠出常量.
                ExpressionInfo initializer_info = require_integer_type(node->expression);
                if (inserted && node->is_const && initializer_info.type == ValueType::INT) {
                    scopes_.back().at(node->name).value = initializer_info.constant_value;
                }
            }

            return NEXT;
        }
        case StatementKind::ASSIGN: {
            // x = x + 2;
            Symbol* symbol = lookup_symbol_in_scopes(node->name);

            if (!symbol || symbol->is_function) {
                report_error_once(node->location, "invalid assignment target");
            } else if (symbol->is_constant) {
                report_error_once(node->location, "assignment to constant");
            }

            require_integer_type(node->expression);
            return NEXT;
        }
        case StatementKind::RETURN: {
            if (return_type_ == Type::VOID) {
                if (node->expression) {
                    check_expression(node->expression);
                    report_error_once(node->location, "void function cannot return a value");
                }
            } else if (!node->expression) {
                report_error_once(node->location, "int function must return a value");
            } else {
                ExpressionInfo return_info = check_expression(node->expression);
                if (return_info.type == ValueType::VOID) {
                    report_error_once(node->location, "return type mismatch");
                }
            }
            return RETURN;
        }
        case StatementKind::BREAK:
        case StatementKind::CONTINUE: {
            if (!loop_depth_) {
                report_error_once(node->location, "loop jump outside while");
                return NEXT;
            }
            if (node->kind == StatementKind::BREAK) {
                return BREAK;
            }
            return CONTINUE;
        }
        case StatementKind::IF: {
            ExpressionInfo condition = require_integer_type(node->condition);
            int then_exits = check_statement(node->then_branch);

            int else_exits = NEXT;
            if (node->else_branch) {
                else_exits = check_statement(node->else_branch);
            }

            if (condition.constant_value) {
                if (*condition.constant_value) {
                    return then_exits;
                }
                return else_exits;
            }

            return then_exits | else_exits;
        }
        case StatementKind::WHILE: {
            ExpressionInfo condition = require_integer_type(node->condition);

            ++loop_depth_;
            int body_exits = check_statement(node->body);
            --loop_depth_;

            if (condition.constant_value && !*condition.constant_value) {
                return NEXT;
            }

            int exits = body_exits & RETURN;
            if (!condition.constant_value || (body_exits & BREAK)) {
                exits |= NEXT;
            }
            return exits;
        }
    }

    return NEXT;
}

}

void check_program_semantics(CompilationUnit* unit, Diagnostics& diagnostics) {
    SemanticChecker checker(diagnostics);
    checker.check_compilation_unit(unit);
}

#include "headers/sema.h"
#include <cstdint>
#include <optional>
#include <set>
#include <unordered_map>

using namespace std;
enum class ValueType { INT, VOID, ERROR };

/* 语法树上挂载的语义信息节点。编译原理课上讲过。 */
struct ExpInfo {
    ValueType type = ValueType::INT;
    optional<int> constant;
};

struct Symbol {
    bool function = false;
    bool constant = false;
    Type type = Type::INT;
    size_t parameter_count = 0;
    SourceLoc loc;
    optional<int> value;
};

/* 出口集合保留循环跳转, 防止不可达 return 掩盖可达的 break. */
enum Flow { NEXT = 1, RETURN = 2, BREAK = 4, CONTINUE = 8 };

class SemaChecker {
  public:
    explicit SemaChecker(Diagnostics& diagnostics);
    void check_unit(Unit* unit);

  private:
    Diagnostics& diagnostics_;
    vector<unordered_map<string, Symbol>> scopes_;
    set<int> reported_lines_;
    Type return_type_ = Type::VOID;
    int loop_depth_ = 0;

    void error(SourceLoc loc, const string& message);
    Symbol* lookup(const string& name);
    bool declare(const string& name, const Symbol& symbol);
    ExpInfo check_expression(Expression* node);
    ExpInfo require_integer_type(Expression* node);
    int check_statement(Statement* node);
    int check_statement_block(Statement* node, bool enter_scope);
};

SemaChecker::SemaChecker(Diagnostics& diagnostics) : diagnostics_(diagnostics) {}

void SemaChecker::error(SourceLoc loc, const string& message) {
    // 同一行只记一条报错, 避免后续连锁错误刷屏.
    if (reported_lines_.insert(loc.line).second) {
        diagnostics_.report_error(loc, message);
    }
}

/* 在从后往前的每一个作用域都寻找指定的name */
Symbol* SemaChecker::lookup(const string& name) {
    for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope) {
        auto found = scope->find(name);
        if (found != scope->end()) {
            return &found->second;
        }
    }

    return nullptr;
}

/* 向scope_中注册一个<name,Symbol>，记录这个标志符的各种属性 */
bool SemaChecker::declare(const string& name, const Symbol& symbol) {
    auto& scope = scopes_.back();
    if (scope.find(name) != scope.end()) {
        error(symbol.loc, "duplicate declaration: " + name); // 重复声明了
        return false;
    }
    scope.insert({name, symbol});
    return true;
}

/* check functions. We check [type] [func_name] ([params]), then go into the block.
  exits区分不同的返回方式.
*/
void SemaChecker::check_unit(Unit* unit) {
    scopes_.emplace_back();
    declare("getint", {true, false, Type::INT, 0, {}, {}});  // [func,const,type,params,loc,params-val]
    declare("putint", {true, false, Type::VOID, 1, {}, {}}); // 这里getint和putint是必要的,因为libctoy.a

    bool has_main = false;
    for (Func* function : unit->funcs) { // 一个个处理func，有main就记录
        declare(function->name, {true, false, function->return_type, function->params.size(), function->loc, {}});

        if (function->name == "main") {
            has_main = true;
            if (function->return_type != Type::INT || !function->params.empty()) {
                error(function->loc, "main must have signature int main()");
            }
        }

        scopes_.emplace_back(); // remark：上面是处理函数名，下面是函数形参和Stmts，所以新开一个scope
        for (const Parameter& p : function->params) {
            declare(p.name, {false, false, Type::INT, 0, p.loc, {}});
        }

        return_type_ = function->return_type;
        loop_depth_ = 0;
        int exits = check_statement_block(function->body, false);   // 检查返回值
        if (return_type_ == Type::INT && (exits & NEXT)) {
            error(function->body->rbrace_loc, "int function may exit without returning a value");
        }
        scopes_.pop_back();
    }

    if (!has_main) {
        error(unit->end_loc, "missing main");
    }
}

/* 一个表达式的type必须是int，用于 + - * / if(...) 赋值的右边等。  */
ExpInfo SemaChecker::require_integer_type(Expression* node) {
    ExpInfo result = check_expression(node);

    if (result.type == ValueType::VOID) {//在CALL的时候有概率被触发,解决这个问题
        error(node->loc, "void expression used as a value");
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
ExpInfo SemaChecker::check_expression(Expression* node) {
    if (!node) {
        return {ValueType::ERROR, {}};
    }

    if (node->kind == ExpKind::NUMBER) {
        return {ValueType::INT, node->value};
    }

    if (node->kind == ExpKind::VARIABLE || node->kind == ExpKind::CALL) {   // 变量或者函数调用
        Symbol* symbol = lookup(node->name);
        bool valid = symbol && symbol->function == (node->kind == ExpKind::CALL); // 已经声明，且用法和它自己的属性一致（比如没有把函数当变量用）

        if (!valid) {
            error(node->loc, "undeclared name or wrong symbol kind: " + node->name);
        }

        if (node->kind == ExpKind::VARIABLE) { // 如果是变量
            if (valid) {
                return {ValueType::INT, symbol->value};
            }
            return {ValueType::ERROR, {}};
        }

        // 现在处理call的参数
        bool arguments_valid = true;
        for (Expression* argument : node->args) {   // 循环检查每个实参，如果是void就报错
            ExpInfo info = check_expression(argument);
            if (info.type == ValueType::VOID) {
                error(node->loc, "argument must have type int");
            }
            if (info.type != ValueType::INT) {
                arguments_valid = false;
            }
        }

        if (!valid) {
            return {ValueType::ERROR, {}};
        }
        if (node->args.size() != symbol->parameter_count) {
            error(node->loc, "wrong argument count");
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

    // 现在处理 binary or unary
    ExpInfo left = require_integer_type(node->lhs);
    if (node->kind == ExpKind::UNARY) {
        if (left.constant) {
            if (node->unary_op == UnaryOp::MINUS) {
                *left.constant = -*left.constant;
            }
            if (node->unary_op == UnaryOp::NOT) {
                *left.constant = !*left.constant;
            }
        }
        // if (left.constant && (*left.constant < INT32_MIN || *left.constant > INT32_MAX)) {
        //     left.constant.reset();
        // }
        return left;
    }

    ExpInfo right = require_integer_type(node->rhs);
    if (left.type == ValueType::ERROR || right.type == ValueType::ERROR) {
        return {ValueType::ERROR, {}};
    }
    if ((node->binary_op == BinaryOp::DIV || node->binary_op == BinaryOp::MOD) && right.constant && *right.constant == 0) {
        error(node->loc, "constant division or remainder by zero"); // 除0
        return {ValueType::ERROR, {}};
    }
    if (left.constant && node->binary_op == BinaryOp::AND && !*left.constant) { // 能直接算的就直接算
        return {ValueType::INT, 0};
    }
    if (left.constant && node->binary_op == BinaryOp::OR && *left.constant) {
        return {ValueType::INT, 1};
    }
    if (!left.constant || !right.constant) {
        return {};
    }

    int lhs = *left.constant;
    int rhs = *right.constant;
    int value = 0;
    switch (node->binary_op) {
        case BinaryOp::ADD: value = lhs + rhs; break;
        case BinaryOp::SUB: value = lhs - rhs; break;
        case BinaryOp::MUL: value = lhs * rhs; break;
        case BinaryOp::DIV: value = lhs / rhs; break;
        case BinaryOp::MOD: value = lhs % rhs; break;
        case BinaryOp::LT: value = lhs < rhs; break;
        case BinaryOp::GT: value = lhs > rhs; break;
        case BinaryOp::LE: value = lhs <= rhs; break;
        case BinaryOp::GE: value = lhs >= rhs; break;
        case BinaryOp::EQ: value = lhs == rhs; break;
        case BinaryOp::NE: value = lhs != rhs; break;
        case BinaryOp::AND: value = lhs && rhs; break;
        case BinaryOp::OR: value = lhs || rhs; break;
    }
    // if (value < INT32_MIN || value > INT32_MAX) {
    //     return {};
    // }
    return {ValueType::INT, value};
}

/* enter_scope 仅在 block 内还有 {} 包裹的语句时为真, 目的是多开一个独立的作用域.
   例如 int f(int x) { { int x = 1; return x; } }. */
int SemaChecker::check_statement_block(Statement* node, bool enter_scope) {
    if (enter_scope) {
        scopes_.emplace_back();
    }

    int exits = NEXT;
    for (Statement* child : node->stmts) {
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
int SemaChecker::check_statement(Statement* node) {
    switch (node->kind) {
        // 回去,这就是int f(int x) { { int x = 1; return x; } }
        // 注意statement是可以产生block的
        case StatementKind::BLOCK: return check_statement_block(node, true);
        case StatementKind::EMPTY: return NEXT;
        case StatementKind::EXPR: {
            check_expression(node->expr);
            return NEXT;
        }
        case StatementKind::DECL: {
            // int x [= 1];
            bool inserted = declare(node->name, {false, node->is_const, Type::INT, 0, node->loc, {}}); // 当前名字插入 scope_

            if (node->is_const && !node->expr) { // 如果是常量却没有初始化
                error(node->loc, "const requires initializer");
            }

            if (node->expr) { // 如果是int x; 不会进行到这里。如果是 int x = 1 + 2; 就处理1+2.
                ExpInfo info = require_integer_type(node->expr);
                if (inserted && node->is_const && info.type == ValueType::INT) {
                    scopes_.back().at(node->name).value = info.constant;
                }
            }
            return NEXT;
        }
        case StatementKind::ASSIGN: { // 如果是赋值语句，x = x + 2; 分别检查是不是给一个函数名或者常量赋值了
            Symbol* symbol = lookup(node->name);

            if (!symbol || symbol->function) {
                error(node->loc, "invalid assignment target");
            } else if (symbol->constant) {
                error(node->loc, "assignment to constant");
            }

            require_integer_type(node->expr);
            return NEXT;
        }
        case StatementKind::RETURN: {
            if (return_type_ == Type::VOID) { // 应该VOID却返回了值。return_type_在check_unit里面每一个函数都改，全局的，像拨动指针
                if (node->expr) {
                    check_expression(node->expr);
                    error(node->loc, "void function cannot return a value");
                }
            } else if (!node->expr) { // INT没有返回
                error(node->loc, "int function must return a value");
            } else { // INT且带着expr，必须检查这个expr是不是void（比如return一个只返回void的函数）
                ExpInfo info = check_expression(node->expr);
                if (info.type == ValueType::VOID) {
                    error(node->loc, "return type mismatch");
                }
            }
            return RETURN;
        }
        case StatementKind::BREAK:
        case StatementKind::CONTINUE: {
            if (!loop_depth_) { // loop_depth_也是全局的，检查当前嵌套在几层 while 里，是0则表明不在循环却continue/break
                error(node->loc, "loop jump outside while");
                return NEXT;
            }
            if (node->kind == StatementKind::BREAK) {
                return BREAK;
            }
            return CONTINUE;
        }
        case StatementKind::IF: { // 去if/else的分支block然后合并
            ExpInfo condition = require_integer_type(node->cond);
            int then_exits = check_statement(node->then_stmt);

            int else_exits = NEXT;
            if (node->else_stmt) {
                else_exits = check_statement(node->else_stmt);
            }

            if (condition.constant) { // 常量就不用取或了
                if (*condition.constant) {
                    return then_exits;
                }
                return else_exits;
            }

            return then_exits | else_exits;
        }
        case StatementKind::WHILE: {
            ExpInfo condition = require_integer_type(node->cond);

            ++loop_depth_;
            int body_exits = check_statement(node->body);
            --loop_depth_;

            if (condition.constant && !*condition.constant) {
                return NEXT;
            }

            int exits = body_exits & RETURN; // 循环体里 return 的路径会直接离开函数，这个出口要传出去
            if (!condition.constant || (body_exits & BREAK)) { // 条件不是常量可能根本不进入while；有break可能从循环里面出来
                exits |= NEXT;
            }
            return exits;
        }
    }

    return NEXT;
}

void check_program_semantics(Unit* unit, Diagnostics& diags) {
    SemaChecker checker(diags);
    checker.check_unit(unit);
}

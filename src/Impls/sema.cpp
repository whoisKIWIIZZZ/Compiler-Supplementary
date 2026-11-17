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
    std::optional<std::int64_t> constant;
};

struct Symbol {
    bool function = false;
    bool constant = false;
    Type type = Type::INT;
    std::size_t parameter_count = 0;
    SourceLoc location;
    std::optional<std::int64_t> value;
};

/* 出口集合保留循环跳转, 防止不可达 return 掩盖可达的 break. */
enum Flow { NEXT = 1, RETURN = 2, BREAK = 4, CONTINUE = 8 };

class SemanticChecker {
  public:
    explicit SemanticChecker(Diagnostics& diagnostics);
    void check(CompUnit* unit);

  private:
    Diagnostics& diagnostics_;
    std::vector<std::unordered_map<std::string, Symbol>> scopes_;
    std::set<int> reported_lines_;
    Type return_type_ = Type::VOID;
    int loop_depth_ = 0;

    void error(SourceLoc location, const std::string& message);
    Symbol* lookup(const std::string& name);
    bool declare(const std::string& name, const Symbol& symbol);
    ExpressionInfo expression(Expr* node);
    ExpressionInfo require_integer(Expr* node);
    int statement(Stmt* node);
    int block(Stmt* node, bool enter_scope);
};

SemanticChecker::SemanticChecker(Diagnostics& diagnostics) : diagnostics_(diagnostics) {}

//报错.我们多次利用insert的.second特性来保证报错唯一
void SemanticChecker::error(SourceLoc location, const std::string& message) {
    if (reported_lines_.insert(location.line).second) diagnostics_.error(location, message);
}

//查找作用域
Symbol* SemanticChecker::lookup(const std::string& name) {
    for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope) {
        auto found = scope->find(name);
        if (found != scope->end()) return &found->second;
    }
    return nullptr;
}

bool SemanticChecker::declare(const std::string& name, const Symbol& symbol) {
    if (scopes_.back().emplace(name, symbol).second) return true;//对unorderedmap的emplace操作会返回pair<iterator, bool>
    error(symbol.location, "duplicate declaration: " + name);
    return false;
}

/* 按源码顺序登记函数, 当前签名先于函数体入表, 因而允许自身递归. */
void SemanticChecker::check(CompUnit* unit) {
    scopes_.emplace_back();//创建一个新的hash table来建立作用域
    declare("getint", {true, false, Type::INT, 0, {}, {}});//[func,const,type,params,loc,val]
    declare("putint", {true, false, Type::VOID, 1, {}, {}});
    bool has_main = false;
    for (FuncDef* function : unit->funcs) {
        declare(function->name,
                {true, false, function->return_type, function->params.size(), function->loc, {}});
        if (function->name == "main") {
            has_main = true;
            if (function->return_type != Type::INT || !function->params.empty()) {
                error(function->loc, "main must have signature int main()");
            }
        }
        scopes_.emplace_back();
        for (const Param& parameter : function->params) {
            declare(parameter.name, {false, false, Type::INT, 0, parameter.loc, {}});
        }
        return_type_ = function->return_type;
        loop_depth_ = 0;
        int exits = block(function->body, false);
        if (return_type_ == Type::INT && (exits & NEXT)) {
            error(function->body->rbrace_loc, "int function may exit without returning a value");
        }
        scopes_.pop_back();
    }
    if (!has_main) error(unit->end_loc, "missing main");
}

ExpressionInfo SemanticChecker::require_integer(Expr* node) {
    ExpressionInfo result = expression(node);
    if (result.type == ValueType::VOID) {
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
ExpressionInfo SemanticChecker::expression(Expr* node) {
    if (!node) return {ValueType::ERROR, {}};
    if (node->kind == ExprKind::NUMBER) return {ValueType::INT, node->value};
    if (node->kind == ExprKind::VARIABLE || node->kind == ExprKind::CALL) {
        Symbol* symbol = lookup(node->name);
        bool valid = symbol && symbol->function == (node->kind == ExprKind::CALL);
        if (!valid) error(node->loc, "undeclared name or wrong symbol kind: " + node->name);
        if (node->kind == ExprKind::VARIABLE) {
            return valid ? ExpressionInfo{ValueType::INT, symbol->value}
                         : ExpressionInfo{ValueType::ERROR, {}};
        }
        bool arguments_valid = true;
        for (Expr* argument : node->args) {
            ExpressionInfo info = expression(argument);
            if (info.type == ValueType::VOID) error(node->loc, "argument must have type int");
            if (info.type != ValueType::INT) arguments_valid = false;
        }
        if (!valid) return {ValueType::ERROR, {}};
        if (node->args.size() != symbol->parameter_count) {
            error(node->loc, "wrong argument count");
            arguments_valid = false;
        }
        if (!arguments_valid) return {ValueType::ERROR, {}};
        return {symbol->type == Type::INT ? ValueType::INT : ValueType::VOID, {}};
    }
    ExpressionInfo left = require_integer(node->lhs);
    if (node->kind == ExprKind::UNARY) {
        if (left.constant) {
            if (node->unary_op == UnaryOp::MINUS) *left.constant = -*left.constant;
            if (node->unary_op == UnaryOp::NOT) *left.constant = !*left.constant;
        }
        if (left.constant && (*left.constant < INT32_MIN || *left.constant > INT32_MAX)) {
            left.constant.reset();
        }
        return left;
    }
    ExpressionInfo right = require_integer(node->rhs);
    if (left.type == ValueType::ERROR || right.type == ValueType::ERROR) {
        return {ValueType::ERROR, {}};
    }
    if ((node->binary_op == BinaryOp::DIV || node->binary_op == BinaryOp::MOD) && right.constant &&
        *right.constant == 0) {
        error(node->loc, "constant division or remainder by zero");
        return {ValueType::ERROR, {}};
    }
    if (left.constant && node->binary_op == BinaryOp::AND && !*left.constant) {
        return {ValueType::INT, 0};
    }
    if (left.constant && node->binary_op == BinaryOp::OR && *left.constant) {
        return {ValueType::INT, 1};
    }
    if (!left.constant || !right.constant) return {};
    std::int64_t lhs = *left.constant;
    std::int64_t rhs = *right.constant;
    std::int64_t value = 0;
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
    if (value < INT32_MIN || value > INT32_MAX) return {};
    return {ValueType::INT, value};
}

/* enter_scope在一个block里还有{}包裹的语句里才为真,目的是多开一个独立的作用域. 
int f(int x) { { int x = 1; return x; } }
*/

int SemanticChecker::block(Stmt* node, bool enter_scope) {
    if (enter_scope) scopes_.emplace_back();
    int exits = NEXT;
    for (Stmt* child : node->stmts) {
        int child_exits = statement(child);
        if (exits & NEXT) exits = (exits & ~NEXT) | child_exits;
    }
    if (enter_scope) scopes_.pop_back();
    return exits;
}

/* 结构化控制流分析.

    输入: 语句节点及当前函数、循环上下文.
    过程:
      · 声明和表达式检查更新符号信息, 块管理作用域生命周期.
      · 分支合并可达出口, 可证明的条件只保留对应路径.
      · 循环消费自身的 break 与 continue, return 继续向函数传播.
    输出: NEXT、RETURN、BREAK、CONTINUE 的出口集合. */
int SemanticChecker::statement(Stmt* node) {
    switch (node->kind) {
        case StmtKind::BLOCK: return block(node, true);
        case StmtKind::EMPTY: return NEXT;
        case StmtKind::EXPR: expression(node->expr); return NEXT;
        case StmtKind::DECL: {// int x [= 1];
            bool inserted =
                declare(node->name, {false, node->is_const, Type::INT, 0, node->loc, {}});
            if (node->is_const && !node->expr) error(node->loc, "const requires initializer");
            if (node->expr) {
                ExpressionInfo info = require_integer(node->expr);//递归一遍,防止诸如 int x = (1+2);
                if (inserted && node->is_const && info.type == ValueType::INT) {
                    scopes_.back().at(node->name).value = info.constant;
                }
            }
            return NEXT;
        }
        case StmtKind::ASSIGN: {//x = x+2;
            Symbol* symbol = lookup(node->name);
            if (!symbol || symbol->function) error(node->loc, "invalid assignment target");
            else if (symbol->constant) error(node->loc, "assignment to constant");
            require_integer(node->expr);
            return NEXT;
        }
        case StmtKind::RETURN:
            if (return_type_ == Type::VOID) {
                if (node->expr) {
                    expression(node->expr);
                    error(node->loc, "void function cannot return a value");
                }
            } else if (!node->expr) {
                error(node->loc, "int function must return a value");
            } else {
                ExpressionInfo info = expression(node->expr);
                if (info.type == ValueType::VOID) error(node->loc, "return type mismatch");
            }
            return RETURN;
        case StmtKind::BREAK:
        case StmtKind::CONTINUE:
            if (!loop_depth_) {
                error(node->loc, "loop jump outside while");
                return NEXT;
            }
            return node->kind == StmtKind::BREAK ? BREAK : CONTINUE;
        case StmtKind::IF: {
            ExpressionInfo condition = require_integer(node->cond);
            int then_exits = statement(node->then_stmt);
            int else_exits = node->else_stmt ? statement(node->else_stmt) : NEXT;
            if (condition.constant) return *condition.constant ? then_exits : else_exits;
            return then_exits | else_exits;
        }
        case StmtKind::WHILE: {
            ExpressionInfo condition = require_integer(node->cond);
            ++loop_depth_;
            int body_exits = statement(node->body);
            --loop_depth_;
            if (condition.constant && !*condition.constant) return NEXT;
            int exits = body_exits & RETURN;
            if (!condition.constant || (body_exits & BREAK)) exits |= NEXT;
            return exits;
        }
    }
    return NEXT;
}

}

void check_semantics(CompUnit* unit, Diagnostics& diags) {
    SemanticChecker checker(diags);
    checker.check(unit);
}

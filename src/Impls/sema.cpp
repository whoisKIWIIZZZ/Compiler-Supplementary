#include "headers/sema.h"

#include <algorithm>
#include <map>
#include <set>
#include <unordered_map>

using namespace std;

enum class SymbolKind { VARIABLE, CONSTANT, DIMENSION, WEIGHT, FUNCTION, INSTANCE, LAYER };

struct Symbol {
    SymbolKind kind = SymbolKind::VARIABLE;
    Type type = Type::ERROR;
    Func* func = nullptr;    // FUNCTION: 函数本身; INSTANCE: 层的 forward
    Layer* layer = nullptr;  // LAYER
    bool global = false;
};

/* 语句的出口集合. 保留循环跳转, 防止不可达的 return 掩盖可达的 break. */
enum Flow { NEXT = 1, RETURN = 2, BREAK = 4, CONTINUE = 8 };

/* 一次函数调用的记录, 用来沿调用图传播副作用. */
struct CallSite {
    Func* callee = nullptr;
    SourceLoc loc;
};

class SemaChecker {
  public:
    explicit SemaChecker(Diagnostics& diags) : diags_(diags) {}

    void check_unit(Unit* unit);

  private:
    Diagnostics& diags_;
    vector<unordered_map<string, Symbol>> scopes_;
    Func* func_ = nullptr;
    bool in_layer_ = false;
    int loop_depth_ = 0;
    map<Func*, vector<CallSite>> calls_;
    set<Func*> updating_;  // 直接或间接更新权重的函数

    void error(SourceLoc loc, const string& message);
    Symbol* lookup(const string& name);
    void declare(const string& name, SourceLoc loc, Symbol symbol);

    void check_layer(Layer* layer);
    void check_scale(const Expression* expr);
    void check_instance(Instance* inst);
    void check_function(Func* fn);
    void collect_implicit(Func* fn);
    void find_implicit(const Expression* expr, Func* fn);
    void check_dimension(Expression* expr);
    void check_effects(Unit* unit);

    bool is_constant(const Expression* expr);
    Type check_expression(Expression* expr);
    Type check_unary(Expression* expr);
    Type check_binary(Expression* expr);
    Type check_call(Expression* expr);
    Type check_builtin(Expression* expr);
    Type check_value(Expression* expr);
    void check_condition(Expression* expr);
    void require_type(Expression* expr, Type want, const string& what);

    int check_statement(Statement* stmt);
    int check_block(Statement* stmt, bool enter_scope);
    void check_decl(Statement* stmt);
    void check_return(Statement* stmt);
};

/* 实参类型 have 能不能传给 want. 只允许 int 到 float 的隐式转换. */
bool convertible(Type have, Type want) {
    if (have == want || have == Type::ERROR) {
        return true;
    }
    return have == Type::INT && want == Type::FLOAT;
}

bool is_tensor(Type type) {
    return type == Type::TENSOR || type == Type::INDEX;
}

bool is_number(Type type) {
    return type == Type::INT || type == Type::FLOAT;
}

/* 内建签名里一个形参字符对应的检查. */
bool accepts(char want, Type have) {
    switch (want) {
        case 'T': return convertible(have, Type::TENSOR);
        case 'I': return convertible(have, Type::INDEX);
        case 'A': return is_tensor(have) || have == Type::ERROR;
        case 'i': return convertible(have, Type::INT);
        case 'f': return convertible(have, Type::FLOAT);
        case 's': return have == Type::STRING || have == Type::ERROR;
        case 'S': return have == Type::SHAPE || have == Type::ERROR;
        default: return false;
    }
}

void SemaChecker::error(SourceLoc loc, const string& message) {
    diags_.report_error(loc, message);
}

/* 从最内层作用域向外找, 找不到返回空. */
Symbol* SemaChecker::lookup(const string& name) {
    for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope) {
        auto found = scope->find(name);
        if (found != scope->end()) {
            return &found->second;
        }
    }
    return nullptr;
}

/*  在当前作用域登记名字.
    维度变量会出现在形状里, 被遮蔽后报错信息会产生歧义, 因此不允许遮蔽维度和全局名字. */
void SemaChecker::declare(const string& name, SourceLoc loc, Symbol symbol) {
    if (name.empty()) {
        return;
    }
    if (is_builtin(name)) {
        error(loc, "不能重新定义内建函数 " + name);
        return;
    }

    auto& scope = scopes_.back();
    if (scope.find(name) != scope.end()) {
        error(loc, "重复定义: " + name);
        return;
    }

    const Symbol* outer = lookup(name);
    if (outer != nullptr && outer->kind != SymbolKind::VARIABLE) {
        error(loc, "名字 " + name + " 与外层的常量、维度、权重、函数或层冲突");
        return;
    }

    symbol.global = scopes_.size() == 1;
    scope.insert({name, symbol});
}

/*  检查整个源文件

    过程:
      · 先登记全局常量与层, 它们只能引用前面的定义.
      · 再登记顶层实例与全部函数名, 使函数之间可以互相调用.
      · 逐个检查函数体, 最后沿调用图检查副作用. */
void SemaChecker::check_unit(Unit* unit) {
    scopes_.emplace_back();

    for (Statement* stmt : unit->consts) {
        if (!is_number(stmt->spec.kind)) {
            error(stmt->spec.loc, "全局常量只能是 int 或 float");
        }
        if (!stmt->expr) {
            continue;
        }
        if (!is_constant(stmt->expr)) {
            error(stmt->expr->loc, "全局常量的初值必须是编译期常量");
        }
        require_type(stmt->expr, stmt->spec.kind, "常量 " + stmt->name + " 的初值");
        declare(stmt->name, stmt->loc, {SymbolKind::CONSTANT, stmt->spec.kind});
    }

    // 层里可以调用全局函数, 所以先登记函数名再检查层.
    for (Func* fn : unit->funcs) {
        declare(fn->name, fn->loc, {SymbolKind::FUNCTION, fn->ret.kind, fn});
        if (fn->name == "main" && (fn->ret.kind != Type::VOID || !fn->params.empty())) {
            error(fn->loc, "main 的形式必须是 void main()");
        }
    }
    for (Func* fn : unit->funcs) {
        collect_implicit(fn);
    }

    for (Layer* layer : unit->layers) {
        check_layer(layer);
    }
    for (Instance* inst : unit->instances) {
        check_instance(inst);
    }
    for (Func* fn : unit->funcs) {
        check_function(fn);
    }
    check_effects(unit);
}

void SemaChecker::check_layer(Layer* layer) {
    in_layer_ = true;
    scopes_.emplace_back();
    for (const Parameter& dim : layer->dims) {
        declare(dim.name, dim.loc, {SymbolKind::DIMENSION, Type::INT});
    }

    static const set<string> inits = {"", "zeros", "ones", "normal", "kaiming", "uniform"};
    for (Weight* weight : layer->weights) {
        if (weight->spec.kind != Type::TENSOR || !weight->spec.shaped) {
            error(weight->spec.loc, "权重必须写成带形状的 Tensor");
        }
        for (Expression* dim : weight->spec.dims) {
            check_dimension(dim);
            if (dim->kind == ExpKind::UNKNOWN) {
                error(dim->loc, "权重的形状不能含未知维度");
            }
        }
        if (inits.count(weight->init) == 0) {
            error(weight->loc, "未知的初始化方式 " + weight->init +
                                   ", 可用 zeros / ones / normal / kaiming / uniform");
        }
        if (weight->scale != nullptr) {
            if (weight->init != "normal" && weight->init != "uniform") {
                error(weight->loc, "只有 normal 和 uniform 可以写尺度");
            }
            require_type(weight->scale, Type::FLOAT, "权重的初始化尺度");
            check_scale(weight->scale);
        } else if (weight->init == "uniform") {
            error(weight->loc, "uniform 必须写出范围, 例如 uniform(0.1)");
        }
        declare(weight->name, weight->loc, {SymbolKind::WEIGHT, Type::TENSOR});
    }
    for (Instance* inst : layer->instances) {
        check_instance(inst);
    }

    if (layer->methods.size() != 1 || layer->methods[0]->name != "forward") {
        error(layer->loc, "layer " + layer->name + " 必须恰好定义一个 forward 函数");
    }
    for (Func* fn : layer->methods) {
        collect_implicit(fn);
        check_function(fn);
    }
    scopes_.pop_back();
    in_layer_ = false;

    // 层体检查完才登记名字, 因此层不能包含自己, 实例关系不会成环.
    Symbol symbol = {SymbolKind::LAYER, Type::ERROR};
    symbol.layer = layer;
    declare(layer->name, layer->loc, symbol);
}

/* 初始化尺度在建层时求值, 那时只有层的维度和全局常量可用. */
void SemaChecker::check_scale(const Expression* expr) {
    switch (expr->kind) {
        case ExpKind::NUMBER:
        case ExpKind::REAL: return;
        case ExpKind::VARIABLE: {
            const Symbol* symbol = lookup(expr->name);
            const bool usable = symbol != nullptr && (symbol->kind == SymbolKind::DIMENSION ||
                                                      symbol->kind == SymbolKind::CONSTANT);
            if (usable || symbol == nullptr) {
                return;
            }
            break;
        }
        case ExpKind::UNARY:
            if (expr->unary_op != UnaryOp::NOT) {
                check_scale(expr->lhs);
                return;
            }
            break;
        case ExpKind::BINARY: {
            const BinaryOp op = expr->binary_op;
            if (op == BinaryOp::ADD || op == BinaryOp::SUB || op == BinaryOp::MUL ||
                op == BinaryOp::DIV) {
                check_scale(expr->lhs);
                check_scale(expr->rhs);
                return;
            }
            break;
        }
        case ExpKind::CALL:
            if (expr->name == "sqrt" && expr->args.size() == 1) {
                check_scale(expr->args[0]);
                return;
            }
            break;
        default: break;
    }
    error(expr->loc, "初始化尺度只能使用数字、层的维度、全局常量、+ - * / 和 sqrt");
}

void SemaChecker::check_instance(Instance* inst) {
    for (Expression* arg : inst->args) {
        check_dimension(arg);
    }

    Symbol* symbol = lookup(inst->layer);
    if (symbol == nullptr || symbol->kind != SymbolKind::LAYER) {
        error(inst->layer_loc, "未定义的层: " + inst->layer);
        declare(inst->name, inst->loc, {SymbolKind::INSTANCE, Type::ERROR});
        return;
    }

    Layer* layer = symbol->layer;
    if (inst->args.size() != layer->dims.size()) {
        error(inst->loc, "层 " + layer->name + " 需要 " + to_string(layer->dims.size()) +
                             " 个维度参数, 实际给了 " + to_string(inst->args.size()) + " 个");
    }
    Symbol instance = {SymbolKind::INSTANCE, Type::ERROR};
    if (layer->methods.size() == 1) {
        instance.func = layer->methods[0];
        instance.type = instance.func->ret.kind;
    }
    declare(inst->name, inst->loc, instance);
}

/* 在形参形状里找没有定义过的名字, 把它们登记成隐式维度变量. */
void SemaChecker::find_implicit(const Expression* expr, Func* fn) {
    if (expr == nullptr) {
        return;
    }
    if (expr->kind == ExpKind::VARIABLE) {
        bool is_param = false;
        for (const Parameter& param : fn->params) {
            is_param = is_param || param.name == expr->name;
        }
        vector<string>& dims = fn->implicit_dims;
        const bool seen = find(dims.begin(), dims.end(), expr->name) != dims.end();
        if (!is_param && !seen && lookup(expr->name) == nullptr) {
            dims.push_back(expr->name);
        }
        return;
    }
    find_implicit(expr->lhs, fn);
    find_implicit(expr->rhs, fn);
}

/*  收集隐式维度变量, 并检查每个变量都单独占据某个形参的某一维.
    只以 H*D 这种形式出现的变量无法由实参形状反推, 必须改成显式的 dim 形参. */
void SemaChecker::collect_implicit(Func* fn) {
    for (const Parameter& param : fn->params) {
        for (const Expression* dim : param.spec.dims) {
            find_implicit(dim, fn);
        }
    }

    for (const string& name : fn->implicit_dims) {
        bool bare = false;
        SourceLoc loc = fn->loc;
        for (const Parameter& param : fn->params) {
            for (const Expression* dim : param.spec.dims) {
                bare = bare || (dim->kind == ExpKind::VARIABLE && dim->name == name);
            }
        }
        if (!bare) {
            error(loc, "维度 " + name + " 没有单独出现在任何形参的某一维, 无法反推, 请改成 dim " +
                           name + " 形参");
        }
    }
}

/* 检查签名、权重、实例实参里的维度表达式: 只能由整数、维度变量、全局 int 常量和四则运算组成. */
void SemaChecker::check_dimension(Expression* expr) {
    expr->type = Type::INT;
    switch (expr->kind) {
        case ExpKind::NUMBER:
        case ExpKind::UNKNOWN: return;
        case ExpKind::VARIABLE: {
            const Symbol* symbol = lookup(expr->name);
            const bool usable =
                symbol != nullptr && symbol->type == Type::INT &&
                (symbol->kind == SymbolKind::DIMENSION || symbol->kind == SymbolKind::CONSTANT);
            if (!usable) {
                error(expr->loc, expr->name + " 不是维度变量或 int 常量");
            }
            return;
        }
        case ExpKind::BINARY: {
            const BinaryOp op = expr->binary_op;
            if (op == BinaryOp::ADD || op == BinaryOp::SUB || op == BinaryOp::MUL ||
                op == BinaryOp::DIV) {
                check_dimension(expr->lhs);
                check_dimension(expr->rhs);
                return;
            }
            break;
        }
        default: break;
    }
    error(expr->loc, "维度表达式只能使用整数、维度变量和 + - * /");
}

void SemaChecker::check_function(Func* fn) {
    func_ = fn;
    loop_depth_ = 0;
    scopes_.emplace_back();

    for (const string& name : fn->implicit_dims) {
        declare(name, fn->loc, {SymbolKind::DIMENSION, Type::INT});
    }
    for (const Parameter& param : fn->params) {
        const bool is_dim = param.spec.kind == Type::DIM;
        if (param.spec.kind == Type::VOID) {
            error(param.loc, "形参不能是 void");
        }
        if (is_dim) {
            declare(param.name, param.loc, {SymbolKind::DIMENSION, Type::INT});
        } else {
            declare(param.name, param.loc, {SymbolKind::VARIABLE, param.spec.kind});
        }
    }
    for (Parameter& param : fn->params) {
        for (Expression* dim : param.spec.dims) {
            check_dimension(dim);
        }
    }
    for (Expression* dim : fn->ret.dims) {
        check_dimension(dim);
    }

    // 形参与函数体最外层共用同一个作用域.
    const int exits = check_block(fn->body, false);
    if (fn->ret.kind != Type::VOID && (exits & NEXT)) {
        error(fn->body->rbrace_loc, "函数 " + fn->name + " 可能没有返回值就结束");
    }
    scopes_.pop_back();
}

/*  副作用检查: layer 的 forward 不能直接或间接更新权重.

    优化器把读权重当成纯操作, 一次 forward 期间权重不变是它的前提.
    做法是在调用图上迭代, 把"会更新权重"从被调函数传播到调用者, 直到不动点. */
void SemaChecker::check_effects(Unit* unit) {
    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto& [caller, sites] : calls_) {
            for (const CallSite& site : sites) {
                if (updating_.count(site.callee) != 0 && updating_.insert(caller).second) {
                    changed = true;
                }
            }
        }
    }

    for (Layer* layer : unit->layers) {
        for (Func* fn : layer->methods) {
            for (const CallSite& site : calls_[fn]) {
                if (updating_.count(site.callee) != 0) {
                    error(site.loc, "layer 的 forward 不能调用会更新权重的函数");
                }
            }
        }
    }
}

/* 表达式是否只由字面量、全局常量和运算符组成. */
bool SemaChecker::is_constant(const Expression* expr) {
    switch (expr->kind) {
        case ExpKind::NUMBER:
        case ExpKind::REAL: return true;
        case ExpKind::VARIABLE: {
            const Symbol* symbol = lookup(expr->name);
            return symbol != nullptr && symbol->kind == SymbolKind::CONSTANT;
        }
        case ExpKind::UNARY: return is_constant(expr->lhs);
        case ExpKind::BINARY: {
            const bool logical =
                expr->binary_op == BinaryOp::AND || expr->binary_op == BinaryOp::OR;
            return !logical && is_constant(expr->lhs) && is_constant(expr->rhs);
        }
        default: return false;
    }
}

/* 求类型并写回节点. 已经报过错的子表达式得到 ERROR, 上层不再重复报. */
Type SemaChecker::check_expression(Expression* expr) {
    switch (expr->kind) {
        case ExpKind::NUMBER: expr->type = Type::INT; break;
        case ExpKind::REAL: expr->type = Type::FLOAT; break;
        case ExpKind::TEXT: expr->type = Type::STRING; break;
        case ExpKind::UNARY: expr->type = check_unary(expr); break;
        case ExpKind::BINARY: expr->type = check_binary(expr); break;
        case ExpKind::CALL: expr->type = check_call(expr); break;
        case ExpKind::SHAPE:
            for (Expression* dim : expr->args) {
                require_type(dim, Type::INT, "形状的每一维");
            }
            expr->type = Type::SHAPE;
            break;
        case ExpKind::UNKNOWN:
            error(expr->loc, "? 只能用在类型标注里");
            expr->type = Type::ERROR;
            break;
        case ExpKind::VARIABLE: {
            const Symbol* symbol = lookup(expr->name);
            expr->type = Type::ERROR;
            if (symbol == nullptr) {
                error(expr->loc, "未定义的名字: " + expr->name);
            } else if (symbol->kind == SymbolKind::FUNCTION ||
                       symbol->kind == SymbolKind::INSTANCE || symbol->kind == SymbolKind::LAYER) {
                error(expr->loc, expr->name + " 不是变量, 不能直接当值使用");
            } else {
                expr->type = symbol->type;
            }
            break;
        }
    }
    return expr->type;
}

/* 求一个要参与运算的值的类型, 排除 void、字符串和形状列表. */
Type SemaChecker::check_value(Expression* expr) {
    const Type type = check_expression(expr);
    if (type == Type::VOID || type == Type::STRING || type == Type::SHAPE) {
        error(expr->loc, string(type_name(type)) + " 不能参与运算");
        return Type::ERROR;
    }
    return type;
}

void SemaChecker::require_type(Expression* expr, Type want, const string& what) {
    const Type have = check_expression(expr);
    if (!convertible(have, want)) {
        error(expr->loc, what + "需要 " + type_name(want) + ", 实际是 " + type_name(have));
    }
}

Type SemaChecker::check_unary(Expression* expr) {
    const Type type = check_value(expr->lhs);
    if (type == Type::ERROR) {
        return type;
    }
    if (type == Type::INDEX) {
        error(expr->loc, "Index 不能参与算术运算");
        return Type::ERROR;
    }
    if (expr->unary_op == UnaryOp::NOT && type != Type::INT) {
        error(expr->loc, "! 需要 int, 实际是 " + string(type_name(type)));
        return Type::ERROR;
    }
    return type;
}

Type SemaChecker::check_binary(Expression* expr) {
    const Type left = check_value(expr->lhs);
    const Type right = check_value(expr->rhs);
    if (left == Type::ERROR || right == Type::ERROR) {
        return Type::ERROR;
    }

    const string pair = string(type_name(left)) + " 和 " + type_name(right);
    const string op = binary_name(expr->binary_op);
    const bool numbers = is_number(left) && is_number(right);
    const bool ints = left == Type::INT && right == Type::INT;

    switch (expr->binary_op) {
        case BinaryOp::ADD:
        case BinaryOp::SUB:
        case BinaryOp::MUL:
        case BinaryOp::DIV:
            if (left == Type::INDEX || right == Type::INDEX) {
                error(expr->loc, "Index 不能参与算术运算");
                return Type::ERROR;
            }
            if (!numbers) {
                return Type::TENSOR;
            }
            return ints ? Type::INT : Type::FLOAT;
        case BinaryOp::MATMUL:
            if (left == Type::TENSOR && right == Type::TENSOR) {
                return Type::TENSOR;
            }
            error(expr->loc, "@ 的两边都必须是 Tensor, 实际是 " + pair);
            return Type::ERROR;
        case BinaryOp::LT:
        case BinaryOp::GT:
        case BinaryOp::LE:
        case BinaryOp::GE:
        case BinaryOp::EQ:
        case BinaryOp::NE:
            if (numbers) {
                return Type::INT;
            }
            error(expr->loc, op + " 只能比较标量, 实际是 " + pair);
            return Type::ERROR;
        case BinaryOp::MOD:
        case BinaryOp::AND:
        case BinaryOp::OR:
            if (ints) {
                return Type::INT;
            }
            error(expr->loc, op + " 的两边都必须是 int, 实际是 " + pair);
            return Type::ERROR;
    }
    return Type::ERROR;
}

/* 按实参个数和类型选内建重载. 没有合适的就报错. */
Type SemaChecker::check_builtin(Expression* expr) {
    vector<const Builtin*> overloads = find_builtins(expr->name);
    string have;
    bool poisoned = false;
    for (Expression* arg : expr->args) {
        const Type type = check_expression(arg);
        have += have.empty() ? "" : ", ";
        have += type_name(type);
        poisoned = poisoned || type == Type::ERROR;
        if (type == Type::VOID) {
            error(arg->loc, "void 不能作为实参");
            poisoned = true;
        }
    }

    if (overloads[0]->id == BuiltinId::PRINT) {
        for (Expression* arg : expr->args) {
            if (arg->type == Type::SHAPE) {
                error(arg->loc, "print 不能输出形状列表");
            }
        }
        expr->builtin = overloads[0];
        return Type::VOID;
    }

    for (const Builtin* candidate : overloads) {
        bool matched = candidate->params.size() == expr->args.size();
        for (size_t i = 0; matched && i < expr->args.size(); ++i) {
            matched = accepts(candidate->params[i], expr->args[i]->type);
        }
        if (matched) {
            expr->builtin = candidate;
            break;
        }
    }
    if (expr->builtin == nullptr) {
        if (!poisoned) {
            error(expr->loc, "内建函数 " + expr->name + " 没有接受 (" + have + ") 的形式");
        }
        return Type::ERROR;
    }

    const BuiltinId id = expr->builtin->id;
    if (id == BuiltinId::UPDATE || id == BuiltinId::RESTORE) {
        updating_.insert(func_);
        if (in_layer_) {
            error(expr->loc, "layer 的 forward 不能更新权重");
        }
    }
    switch (expr->builtin->result) {
        case 'T': return Type::TENSOR;
        case 'I': return Type::INDEX;
        case 'i': return Type::INT;
        case 'f': return Type::FLOAT;
        case '0': return expr->args[0]->type;
        default: return Type::VOID;
    }
}

Type SemaChecker::check_call(Expression* expr) {
    if (is_builtin(expr->name)) {
        return check_builtin(expr);
    }

    const Symbol* symbol = lookup(expr->name);
    const bool callable = symbol != nullptr && (symbol->kind == SymbolKind::FUNCTION ||
                                                symbol->kind == SymbolKind::INSTANCE);
    if (!callable) {
        error(expr->loc, symbol == nullptr ? "未定义的函数或层实例: " + expr->name
                                           : expr->name + " 不能被调用");
        for (Expression* arg : expr->args) {
            check_expression(arg);
        }
        return Type::ERROR;
    }
    if (in_layer_ && symbol->kind == SymbolKind::INSTANCE && symbol->global) {
        error(expr->loc, "layer 里只能使用自己的子层, 不能使用顶层实例 " + expr->name);
    }

    Func* callee = symbol->func;
    const Type result = symbol->type;
    if (callee == nullptr) {
        return Type::ERROR;
    }
    calls_[func_].push_back({callee, expr->loc});

    if (callee->params.size() != expr->args.size()) {
        error(expr->loc, expr->name + " 需要 " + to_string(callee->params.size()) +
                             " 个实参, 实际给了 " + to_string(expr->args.size()) + " 个");
    }
    for (size_t i = 0; i < expr->args.size(); ++i) {
        if (i >= callee->params.size()) {
            check_expression(expr->args[i]);
            continue;
        }
        Type want = callee->params[i].spec.kind;
        if (want == Type::DIM) {
            want = Type::INT;
        }
        require_type(expr->args[i], want, "实参 " + callee->params[i].name + " ");
    }
    return result;
}

void SemaChecker::check_condition(Expression* expr) {
    const Type type = check_expression(expr);
    if (type != Type::INT && type != Type::ERROR) {
        error(expr->loc, "条件必须是 int, 实际是 " + string(type_name(type)));
    }
}

int SemaChecker::check_block(Statement* stmt, bool enter_scope) {
    if (enter_scope) {
        scopes_.emplace_back();
    }

    int exits = NEXT;
    for (Statement* child : stmt->stmts) {
        const int child_exits = check_statement(child);
        // 前面的语句已经不会往下走时, 后面的出口不可达, 不计入.
        if (exits & NEXT) {
            exits = (exits & ~NEXT) | child_exits;
        }
    }

    if (enter_scope) {
        scopes_.pop_back();
    }
    return exits;
}

void SemaChecker::check_decl(Statement* stmt) {
    const Type want = stmt->spec.kind;
    for (Expression* dim : stmt->spec.dims) {
        if (dim->kind != ExpKind::UNKNOWN) {
            require_type(dim, Type::INT, "形状的每一维");
        }
    }
    if (want == Type::VOID) {
        error(stmt->spec.loc, "变量不能是 void");
    }
    require_type(stmt->expr, want, "变量 " + stmt->name + " 的初值");

    // 初值检查完再登记, 这样 Tensor x = x; 里的 x 指向外层.
    const SymbolKind kind = stmt->is_const ? SymbolKind::CONSTANT : SymbolKind::VARIABLE;
    declare(stmt->name, stmt->loc, {kind, want});
}

void SemaChecker::check_return(Statement* stmt) {
    const Type want = func_->ret.kind;
    if (want == Type::VOID) {
        if (stmt->expr) {
            check_expression(stmt->expr);
            error(stmt->loc, "void 函数不能返回值");
        }
        return;
    }
    if (!stmt->expr) {
        error(stmt->loc, "函数 " + func_->name + " 必须返回 " + type_name(want));
        return;
    }
    require_type(stmt->expr, want, "返回值");
}

/*  结构化控制流分析, 返回语句的出口集合.
      · 分支合并两边的出口.
      · 循环消费自己的 break 与 continue, return 继续向函数传播. */
int SemaChecker::check_statement(Statement* stmt) {
    switch (stmt->kind) {
        case StatementKind::BLOCK: return check_block(stmt, true);
        case StatementKind::EMPTY: return NEXT;
        case StatementKind::EXPR: check_expression(stmt->expr); return NEXT;
        case StatementKind::DECL: check_decl(stmt); return NEXT;
        case StatementKind::ASSIGN: {
            const Symbol* symbol = lookup(stmt->name);
            if (symbol == nullptr) {
                error(stmt->loc, "未定义的变量: " + stmt->name);
                check_expression(stmt->expr);
                return NEXT;
            }
            if (symbol->kind != SymbolKind::VARIABLE) {
                error(stmt->loc, "不能给 " + stmt->name + " 赋值, 它不是变量");
                check_expression(stmt->expr);
                return NEXT;
            }
            require_type(stmt->expr, symbol->type, "变量 " + stmt->name + " ");
            return NEXT;
        }
        case StatementKind::RETURN: check_return(stmt); return RETURN;
        case StatementKind::BREAK:
        case StatementKind::CONTINUE:
            if (loop_depth_ == 0) {
                error(stmt->loc, "break 和 continue 只能出现在循环里");
                return NEXT;
            }
            return stmt->kind == StatementKind::BREAK ? BREAK : CONTINUE;
        case StatementKind::IF: {
            check_condition(stmt->cond);
            // 分支不写花括号时也单独开作用域, 防止声明漏到外面.
            scopes_.emplace_back();
            const int then_exits = check_statement(stmt->then_stmt);
            scopes_.pop_back();
            if (!stmt->else_stmt) {
                return then_exits | NEXT;
            }
            scopes_.emplace_back();
            const int else_exits = check_statement(stmt->else_stmt);
            scopes_.pop_back();
            return then_exits | else_exits;
        }
        case StatementKind::WHILE: {
            check_condition(stmt->cond);
            ++loop_depth_;
            scopes_.emplace_back();
            const int body_exits = check_statement(stmt->body);
            scopes_.pop_back();
            --loop_depth_;

            const bool endless = stmt->cond->kind == ExpKind::NUMBER && stmt->cond->value != 0;
            int exits = body_exits & RETURN;
            if (!endless || (body_exits & BREAK)) {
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

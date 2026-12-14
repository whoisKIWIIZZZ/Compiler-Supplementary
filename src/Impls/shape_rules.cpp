#include "headers/shape_rules.h"

#include <algorithm>
#include <map>

#include "headers/ir_util.h"
using namespace std;

bool is_tensor(IRType type) {
    return type == IRType::TENSOR || type == IRType::INDEX;
}

Shape make_shape(const vector<Poly>& dims) {
    Shape shape;
    shape.known = true;
    shape.dims = dims;
    return shape;
}

/* 秩未知的形状. quiet 为真时后续不再为它报警. */
Shape unknown_shape(bool quiet) {
    Shape shape;
    shape.quiet = quiet;
    return shape;
}

Poly product_of(const vector<Poly>& dims) {
    Poly total = make_poly(1);
    for (const Poly& dim : dims) {
        total = total * dim;
    }
    return total;
}

/* 一条指令的抽象结果, poly 与 shape 按类型只用其中一个. */
struct Fact {
    Poly poly = unknown_poly();
    Shape shape;
};

class ShapeChecker {
  public:
    ShapeChecker(Function* f, Diagnostics& diags) : func_(f), diags_(diags) {}

    void run(bool report);

  private:
    Function* func_;
    Diagnostics& diags_;
    bool report_ = false;

    void fail(SourceLoc loc, const string& message);
    void warn(SourceLoc loc, const string& message);

    void bind_args();
    bool join_fact(Value* x, const Fact& fact);
    Fact infer(Value* x);
    Fact infer_phi(const Value* x);
    Poly infer_scalar(const Value* x);
    Shape infer_broadcast(const Value* x, const Shape& a, const Shape& b, const string& what);
    Shape infer_matmul(const Value* x);
    Shape infer_assert(Value* x);
    Fact infer_call(Value* x);
    Fact infer_builtin(const Value* x);

    Shape infer_reduce(const Value* x);
    Shape infer_transpose(const Value* x);
    Shape infer_reshape(const Value* x);
    Shape infer_flatten(const Value* x);
    Shape infer_concat(const Value* x);
    Shape infer_slice(const Value* x);
    Shape infer_window(const Value* x);
    Shape infer_embedding(const Value* x);
    Shape infer_entropy(const Value* x);
    Shape infer_create(const Value* x);
    Shape infer_take(const Value* x);
    Shape infer_replace(const Value* x);
    Shape infer_resize(const Value* x);
    Poly window_size(const Value* x, const Poly& input, const Poly& kernel, const Poly& stride,
                     const Poly& padding);

    bool require_equal(const Poly& a, const Poly& b, SourceLoc loc, const string& message);
    bool require_rank(const Value* x, const Shape& shape, size_t rank, const string& what);
    void require_range(const Poly& slack, SourceLoc loc, const string& message);
    void require_positive(const Poly& dim, SourceLoc loc, const string& what);
    int read_axis(const Value* x, int operand, const Shape& shape);
};

// ---------------------------------------------------------------- 诊断与基本要求

void ShapeChecker::fail(SourceLoc loc, const string& message) {
    if (report_) {
        diags_.report_error(loc, message);
    }
}

void ShapeChecker::warn(SourceLoc loc, const string& message) {
    if (report_) {
        diags_.report_warning(loc, "无法静态排除: " + message);
    }
}

/* 反例的说明文字. 两边都是常数时没有变量可写, 返回空串. */
string explain(const Assignment& witness) {
    if (witness.empty()) {
        return "";
    }
    return ", 反例: " + format_assignment(witness);
}

/*  要求 a == b 对任意取值成立. message 说明要求的来源.
    返回 false 表示已经报错; 无法判断时给警告并返回 true. */
bool ShapeChecker::require_equal(const Poly& a, const Poly& b, SourceLoc loc,
                                 const string& message) {
    const string need = message + ", 需要 " + format_poly(a) + " == " + format_poly(b);
    Assignment witness;
    switch (compare_equal(a, b, witness)) {
        case Verdict::PROVED: return true;
        case Verdict::UNKNOWN: warn(loc, need); return true;
        case Verdict::REFUTED: fail(loc, need + explain(witness)); return false;
    }
    return true;
}

/* 要求张量的秩等于 rank. 秩未知时警告并返回 false, 调用方按未知处理. */
bool ShapeChecker::require_rank(const Value* x, const Shape& shape, size_t rank,
                                const string& what) {
    if (!shape.known) {
        if (!shape.quiet) {
            warn(x->loc, what + "不是 " + to_string(rank) + " 维");
        }
        return false;
    }
    if (shape.dims.size() != rank) {
        fail(x->loc,
             what + "必须是 " + to_string(rank) + " 维, 实际形状是 " + format_shape(shape));
        return false;
    }
    return true;
}

/*  要求 slack >= 0, 用于下标范围和窗口尺寸.
    常数不满足时是错误. 含变量时只警告: 大小够不够取决于实际输入, 框架在运行时也会检查. */
void ShapeChecker::require_range(const Poly& slack, SourceLoc loc, const string& message) {
    Assignment witness;
    const Verdict verdict = prove_nonneg(slack, witness);
    if (verdict == Verdict::PROVED) {
        return;
    }
    if (constant_of(slack)) {
        fail(loc, message);
    } else {
        warn(loc, message + explain(witness));
    }
}

void ShapeChecker::require_positive(const Poly& dim, SourceLoc loc, const string& what) {
    optional<long long> value = constant_of(dim);
    if (value && *value < 1) {
        fail(loc, what + "必须是正整数, 实际是 " + to_string(*value));
    }
}

/*  读取轴参数并规范成从 0 开始的下标, 负数从末尾数.
    轴必须是编译期常量. 出错时报错并返回 -1. */
int ShapeChecker::read_axis(const Value* x, int operand, const Shape& shape) {
    optional<long long> axis = constant_of(x->ops[operand]->poly);
    if (!axis) {
        fail(x->loc, x->builtin->name + " 的轴必须是编译期常量");
        return -1;
    }

    const long long rank = shape.dims.size();
    if (*axis < -rank || *axis >= rank) {
        fail(x->loc, x->builtin->name + " 的轴 " + to_string(*axis) + " 超出范围, 形状是 " +
                         format_shape(shape));
        return -1;
    }
    return *axis < 0 ? *axis + rank : *axis;
}

// ---------------------------------------------------------------- 不动点迭代

/* 形参的初始抽象值来自签名: dim 形参是一个符号, 普通 int 形参未知. */
void ShapeChecker::bind_args() {
    for (size_t i = 0; i < func_->args.size(); ++i) {
        Value* arg = func_->args[i];
        arg->reached = true;
        arg->poly = func_->dim_args[i] ? make_symbol(arg->hint) : unknown_poly();
        arg->shape = func_->arg_shapes[i].shaped ? make_shape(func_->arg_shapes[i].dims)
                                                 : unknown_shape(false);
    }
}

/* 常量与 UNDEF 不是指令, 没有经过迭代, 用到之前在这里补上抽象值. */
void prepare_operands(Value* x) {
    for (Value* op : x->ops) {
        if (op->kind == ValueKind::CONST) {
            op->reached = true;
            op->poly = op->type == IRType::INT ? make_poly(op->number) : unknown_poly();
        }
        if (op->kind == ValueKind::UNKNOWN) {
            op->reached = true;
            op->poly = unknown_poly();
        }
    }
}

Poly join_poly(const Poly& a, const Poly& b) {
    return a == b ? a : unknown_poly();
}

Shape join_shape(const Shape& a, const Shape& b) {
    const bool quiet = a.quiet || b.quiet;
    if (!a.known || !b.known || a.dims.size() != b.dims.size()) {
        return unknown_shape(quiet);
    }

    Shape joined = a;
    joined.quiet = quiet;
    for (size_t i = 0; i < a.dims.size(); ++i) {
        joined.dims[i] = join_poly(a.dims[i], b.dims[i]);
    }
    return joined;
}

/* 把新结果并入 x 的旧值, 保证只升不降. 返回是否变化. */
bool ShapeChecker::join_fact(Value* x, const Fact& fact) {
    if (!x->reached) {
        x->reached = true;
        x->poly = fact.poly;
        x->shape = fact.shape;
        return true;
    }

    const Poly poly = join_poly(x->poly, fact.poly);
    const Shape shape = join_shape(x->shape, fact.shape);
    const bool changed = poly != x->poly || !(shape == x->shape);
    x->poly = poly;
    x->shape = shape;
    return changed;
}

/*  对一个函数求不动点, 再报告诊断

    过程:
      · 按支配树先序反复扫描所有指令, 操作数还没有值的指令先跳过.
      · 一轮没有变化时到达不动点.
      · 迭代中途的值还不准, 所以迭代时不报诊断, 稳定后单独扫一遍来报. */
void ShapeChecker::run(bool report) {
    for (BasicBlock* bb : func_->blocks) {
        for (Value* x : bb->insts) {
            x->reached = false;
            prepare_operands(x);
        }
    }
    bind_args();

    const DomTree dt = build_dominators(func_);
    auto ready = [](const Value* x) {
        if (x->op == Opcode::PHI) {
            return any_of(x->ops.begin(), x->ops.end(),
                          [](const Value* op) { return op->reached; });
        }
        return all_of(x->ops.begin(), x->ops.end(), [](const Value* op) { return op->reached; });
    };

    report_ = false;
    bool changed = true;
    while (changed) {
        changed = false;
        for (BasicBlock* bb : dt.order) {
            for (Value* x : bb->insts) {
                if (ready(x) && join_fact(x, infer(x))) {
                    changed = true;
                }
            }
        }
    }

    report_ = report;
    if (!report) {
        return;
    }
    for (BasicBlock* bb : dt.order) {
        for (Value* x : bb->insts) {
            if (ready(x)) {
                infer(x);
            }
        }
    }
}

Fact ShapeChecker::infer(Value* x) {
    Fact fact;
    switch (x->op) {
        case Opcode::PHI: return infer_phi(x);
        case Opcode::CALL: return infer_call(x);
        case Opcode::BUILTIN: return infer_builtin(x);
        case Opcode::MATMUL: fact.shape = infer_matmul(x); return fact;
        case Opcode::ASSERT: fact.shape = infer_assert(x); return fact;
        case Opcode::DIM: fact.poly = make_symbol(x->text); return fact;
        case Opcode::WEIGHT:
            for (const WeightInfo& weight : func_->layer->weights) {
                if (weight.name == x->text) {
                    fact.shape = make_shape(weight.dims);
                }
            }
            return fact;
        default: break;
    }

    if (x->type == IRType::INT) {
        fact.poly = infer_scalar(x);
    }
    if (is_tensor(x->type)) {
        // 逐元素运算. 一边是标量时结果取张量那边的形状.
        const Value* a = x->ops[0];
        const Value* b = x->ops[1];
        if (!is_tensor(a->type)) {
            fact.shape = b->shape;
        } else if (!is_tensor(b->type)) {
            fact.shape = a->shape;
        } else {
            fact.shape = infer_broadcast(x, a->shape, b->shape, "逐元素运算");
        }
    }
    return fact;
}

Fact ShapeChecker::infer_phi(const Value* x) {
    Fact fact;
    bool first = true;
    for (const Value* op : x->ops) {
        if (!op->reached) {
            continue;
        }
        if (first) {
            fact.poly = op->poly;
            fact.shape = op->shape;
            first = false;
        } else {
            fact.poly = join_poly(fact.poly, op->poly);
            fact.shape = join_shape(fact.shape, op->shape);
        }
    }
    return fact;
}

/* 整数运算的符号求值. 浮点参与的比较没有符号值. */
Poly ShapeChecker::infer_scalar(const Value* x) {
    const Value* left = x->ops[0];
    const Poly& a = left->poly;
    const Poly& b = x->ops.size() > 1 ? x->ops[1]->poly : a;
    const optional<long long> divisor = constant_of(b);

    switch (x->op) {
        case Opcode::ADD: return a + b;
        case Opcode::SUB: return a - b;
        case Opcode::MUL: return a * b;
        case Opcode::DIV:
        case Opcode::MOD:
            if (divisor && *divisor == 0) {
                fail(x->loc, "整数除以零");
                return unknown_poly();
            }
            if (x->op == Opcode::DIV) {
                return divide_floor(a, b);
            }
            return a - b * divide_floor(a, b);
        case Opcode::NOT: {
            const optional<long long> value = constant_of(a);
            return value ? make_poly(*value == 0) : unknown_poly();
        }
        case Opcode::CMP: {
            // 差是常数时, 大小关系与变量取值无关, 例如 B + 1 > B.
            const optional<long long> gap = constant_of(a - b);
            if (!gap) {
                return unknown_poly();
            }
            switch (x->pred) {
                case CmpPred::EQ: return make_poly(*gap == 0);
                case CmpPred::NE: return make_poly(*gap != 0);
                case CmpPred::LT: return make_poly(*gap < 0);
                case CmpPred::GT: return make_poly(*gap > 0);
                case CmpPred::LE: return make_poly(*gap <= 0);
                case CmpPred::GE: return make_poly(*gap >= 0);
            }
            return unknown_poly();
        }
        default: return unknown_poly();
    }
}

// ---------------------------------------------------------------- 运算符

/*  NumPy 广播规则

    从最后一维对齐, 每一维要求相等或者有一边恒为 1.
    变量可以取到 1, 但规则要求对任意取值成立, 所以 N 与 M 仍然是错误. */
Shape ShapeChecker::infer_broadcast(const Value* x, const Shape& a, const Shape& b,
                                    const string& what) {
    const string both = what + "的形状无法广播: 左 " + format_shape(a) + ", 右 " + format_shape(b);
    if (!a.known || !b.known) {
        const bool quiet = a.quiet || b.quiet;
        if (!quiet) {
            warn(x->loc, both);
        }
        return unknown_shape(quiet);
    }

    const size_t rank = max(a.dims.size(), b.dims.size());
    vector<Poly> dims(rank);
    for (size_t i = 0; i < rank; ++i) {
        // i 从末尾数起, 较短的一边前面补 1.
        const Poly left = i < a.dims.size() ? a.dims[a.dims.size() - 1 - i] : make_poly(1);
        const Poly right = i < b.dims.size() ? b.dims[b.dims.size() - 1 - i] : make_poly(1);
        Poly& out = dims[rank - 1 - i];
        const optional<long long> left_const = constant_of(left);
        const optional<long long> right_const = constant_of(right);

        if (left_const && *left_const == 1) {
            out = right;
        } else if (right_const && *right_const == 1) {
            out = left;
        } else if (left == right && !left.unknown) {
            out = left;
        } else {
            Assignment witness;
            if (find_conflict(left, right, witness)) {
                fail(x->loc, both + ", 需要 " + format_poly(left) + " == " + format_poly(right) +
                                 explain(witness));
                return unknown_shape(true);
            }
            if (!a.quiet && !b.quiet) {
                warn(x->loc, both);
            }
            // 一边是大于 1 的常数时, 成功广播的结果只能是它.
            out = unknown_poly();
            if (left_const) {
                out = left;
            }
            if (right_const) {
                out = right;
            }
        }
    }

    Shape result = make_shape(dims);
    result.quiet = a.quiet || b.quiet;
    return result;
}

Shape ShapeChecker::infer_matmul(const Value* x) {
    const Shape& a = x->ops[0]->shape;
    const Shape& b = x->ops[1]->shape;
    const string both = "左 " + format_shape(a) + ", 右 " + format_shape(b);
    if (!a.known || !b.known) {
        const bool quiet = a.quiet || b.quiet;
        if (!quiet) {
            warn(x->loc, "矩阵乘 @ 的内维不相等: " + both);
        }
        return unknown_shape(quiet);
    }
    if (a.dims.size() < 2 || b.dims.size() < 2) {
        fail(x->loc, "矩阵乘 @ 的两边都至少要有 2 维: " + both);
        return unknown_shape(true);
    }

    const size_t left_rank = a.dims.size();
    const size_t right_rank = b.dims.size();
    if (!require_equal(a.dims[left_rank - 1], b.dims[right_rank - 2], x->loc,
                       "矩阵乘 @ 的内维不相等: " + both)) {
        return unknown_shape(true);
    }

    // 前面的批维度按广播规则合并.
    const Shape left_batch = make_shape({a.dims.begin(), a.dims.end() - 2});
    const Shape right_batch = make_shape({b.dims.begin(), b.dims.end() - 2});
    Shape result = infer_broadcast(x, left_batch, right_batch, "矩阵乘 @ 批维度");
    if (!result.known) {
        return result;
    }
    result.dims.push_back(a.dims[left_rank - 2]);
    result.dims.push_back(b.dims[right_rank - 1]);
    return result;
}

/*  检查形状标注. 全部维度得证时置 proved, 之后可以删掉这条指令.
    证不出来的维度以标注为准, 因为生成的代码会在运行时检查它. */
Shape ShapeChecker::infer_assert(Value* x) {
    const string owner = x->purpose == "返回值" ? x->purpose : x->purpose + " ";
    const Shape& actual = x->ops[0]->shape;
    vector<Poly> dims;
    for (size_t i = 1; i < x->ops.size(); ++i) {
        dims.push_back(x->ops[i]->poly);
        if (x->ops[i]->kind == ValueKind::CONST) {
            require_positive(dims.back(), x->loc, owner + "标注的维度");
        }
    }
    const Shape expected = make_shape(dims);
    const string message = owner + "的形状与标注不符: 实际 " + format_shape(actual) + ", 标注 " +
                           format_shape(expected);

    x->proved = false;
    if (!actual.known) {
        if (!actual.quiet) {
            warn(x->loc, message);
        }
        return expected;
    }
    if (actual.dims.size() != dims.size()) {
        fail(x->loc, message + ", 维数不同");
        return expected;
    }

    Shape result = expected;
    bool proved = true;
    for (size_t i = 0; i < dims.size(); ++i) {
        // 标注写了 ? 表示不关心这一维, 沿用推导出的结果.
        if (x->ops[i + 1]->kind == ValueKind::UNKNOWN) {
            result.dims[i] = actual.dims[i];
            continue;
        }
        if (!require_equal(actual.dims[i], dims[i], x->loc, message)) {
            return expected;
        }
        proved = proved && actual.dims[i] == dims[i] && !dims[i].unknown;
    }
    x->proved = proved;
    return result;
}

// 形状与值域分析共享同一套调用点维度绑定规则.
map<string, Poly> call_bindings(const Value* x) {
    Function* callee = x->callee;
    map<string, Poly> bindings;
    if (x->instance != nullptr) {
        for (size_t i = 0; i < x->instance->args.size(); ++i) {
            bindings[callee->layer->dims[i]] = x->instance->args[i];
        }
    }
    for (size_t i = 0; i < x->ops.size(); ++i) {
        if (callee->dim_args[i]) {
            bindings[callee->args[i]->hint] = x->ops[i]->poly;
        }
    }

    for (size_t i = 0; i < x->ops.size(); ++i) {
        const Shape& actual = x->ops[i]->shape;
        const Signature& formal = callee->arg_shapes[i];
        if (!formal.shaped || !actual.known || actual.dims.size() != formal.dims.size()) continue;
        for (size_t k = 0; k < formal.dims.size(); ++k) {
            for (const string& dim : callee->implicit_dims) {
                if (formal.dims[k] == make_symbol(dim) && bindings.count(dim) == 0) {
                    bindings[dim] = actual.dims[k];
                }
            }
        }
    }
    // 没有绑定上的隐式维度来自秩未知的实参.
    for (const string& dim : callee->implicit_dims) {
        bindings.insert({dim, unknown_poly()});
    }

    return bindings;
}

/*  按签名检查一次调用

    过程:
      · 先绑定显式维度: 层的维度取实例的实参, dim 形参取对应的 int 实参.
      · 再扫一遍张量形参, 标注里单独出现的隐式维度绑定到实参对应维.
      · 把绑定代入每个形参的标注, 与实参逐维比较.
      · 把绑定代入返回值的标注, 得到结果形状.
    有任何一处无法判断时, 置被调函数的 entry_check, 让它在入口做运行时检查. */
Fact ShapeChecker::infer_call(Value* x) {
    Function* callee = x->callee;
    const string name = x->instance ? x->instance->name : callee->name;
    auto bindings = call_bindings(x);
    bool comparable = true;
    for (size_t i = 0; i < x->ops.size(); ++i) {
        if (callee->dim_args[i]) {
            require_positive(x->ops[i]->poly, x->loc, "维度实参 " + callee->args[i]->hint + " ");
        }
        const Shape& actual = x->ops[i]->shape;
        const Signature& formal = callee->arg_shapes[i];
        if (formal.shaped && actual.known && actual.dims.size() != formal.dims.size()) {
            const string want = format_shape(make_shape(formal.dims));
            fail(x->loc, "调用 " + name + " 时实参 " + callee->args[i]->hint +
                             " 的维数不对: 实际 " + format_shape(actual) + ", 形参 " + want);
            comparable = false;
        }
    }

    for (size_t i = 0; comparable && i < x->ops.size(); ++i) {
        const Shape& actual = x->ops[i]->shape;
        const Signature& formal = callee->arg_shapes[i];
        if (!formal.shaped) {
            continue;
        }
        const string head = "调用 " + name + " 时实参 " + callee->args[i]->hint + " 的形状不符";
        if (!actual.known) {
            if (!actual.quiet) {
                warn(x->loc, head);
            }
            callee->entry_check = callee->entry_check || report_;
            continue;
        }

        vector<Poly> wanted;
        for (const Poly& dim : formal.dims) {
            wanted.push_back(substitute(dim, bindings));
        }
        const string detail = head + ": 实际 " + format_shape(actual) + ", 形参 " +
                              format_shape(make_shape(formal.dims)) + " 即 " +
                              format_shape(make_shape(wanted));
        for (size_t k = 0; k < wanted.size(); ++k) {
            // 隐式维度刚好绑定到未知的这一维, 没有可比较的要求.
            const bool fresh =
                wanted[k].unknown && formal.dims[k].terms.size() == 1 && actual.dims[k].unknown;
            if (formal.dims[k].unknown || fresh) {
                continue;
            }
            if (!require_equal(actual.dims[k], wanted[k], x->loc, detail)) {
                comparable = false;
                break;
            }
            if (actual.dims[k].unknown || wanted[k].unknown) {
                callee->entry_check = callee->entry_check || report_;
            }
        }
    }

    Fact fact;
    if (callee->ret_shape.shaped) {
        vector<Poly> dims;
        for (const Poly& dim : callee->ret_shape.dims) {
            dims.push_back(substitute(dim, bindings));
        }
        fact.shape = make_shape(dims);
        fact.shape.quiet = !comparable;
    } else {
        fact.shape = unknown_shape(!comparable);
    }
    return fact;
}

// ---------------------------------------------------------------- 内建算子

Fact ShapeChecker::infer_builtin(const Value* x) {
    Fact fact;
    switch (x->builtin->id) {
        case BuiltinId::ELEMENTWISE: fact.shape = x->ops[0]->shape; break;
        case BuiltinId::SOFTMAX:
            fact.shape = x->ops[0]->shape;
            if (fact.shape.known) {
                read_axis(x, 1, fact.shape);
            }
            break;
        case BuiltinId::REDUCE_ALL: fact.shape = make_shape({}); break;
        case BuiltinId::REDUCE: fact.shape = infer_reduce(x); break;
        case BuiltinId::TRANSPOSE: fact.shape = infer_transpose(x); break;
        case BuiltinId::RESHAPE: fact.shape = infer_reshape(x); break;
        case BuiltinId::FLATTEN: fact.shape = infer_flatten(x); break;
        case BuiltinId::CONCAT: fact.shape = infer_concat(x); break;
        case BuiltinId::SLICE: fact.shape = infer_slice(x); break;
        case BuiltinId::CONV2D:
        case BuiltinId::POOL2D: fact.shape = infer_window(x); break;
        case BuiltinId::EMBEDDING: fact.shape = infer_embedding(x); break;
        case BuiltinId::CROSS_ENTROPY: fact.shape = infer_entropy(x); break;
        case BuiltinId::EQUAL:
            fact.shape = infer_broadcast(x, x->ops[0]->shape, x->ops[1]->shape, "equal ");
            break;
        case BuiltinId::TAKE: fact.shape = infer_take(x); break;
        case BuiltinId::REPLACE: fact.shape = infer_replace(x); break;
        case BuiltinId::RESIZE: fact.shape = infer_resize(x); break;
        case BuiltinId::CREATE:
        case BuiltinId::LOAD:
        case BuiltinId::IMAGES:
        case BuiltinId::LABELS: fact.shape = infer_create(x); break;
        case BuiltinId::SIZE: {
            const Shape& shape = x->ops[0]->shape;
            const int axis = shape.known ? read_axis(x, 1, shape) : -1;
            if (axis >= 0) {
                fact.poly = shape.dims[axis];
            }
            break;
        }
        case BuiltinId::ITEM:
        case BuiltinId::UPDATE: {
            const Shape& shape = x->ops[0]->shape;
            require_rank(x, shape, 0, x->builtin->name + " 的第一个实参");
            break;
        }
        case BuiltinId::SCALAR:
        case BuiltinId::RANDINT:
        case BuiltinId::RESTORE:
        case BuiltinId::OUTPUT:
        case BuiltinId::PRINT: break;
    }
    return fact;
}

Shape ShapeChecker::infer_reduce(const Value* x) {
    Shape shape = x->ops[0]->shape;
    if (!shape.known) {
        return shape;
    }
    const int axis = read_axis(x, 1, shape);
    if (axis < 0) {
        return unknown_shape(true);
    }
    shape.dims.erase(shape.dims.begin() + axis);
    return shape;
}

Shape ShapeChecker::infer_transpose(const Value* x) {
    Shape shape = x->ops[0]->shape;
    if (!shape.known) {
        return shape;
    }
    const int first = read_axis(x, 1, shape);
    const int second = read_axis(x, 2, shape);
    if (first < 0 || second < 0) {
        return unknown_shape(true);
    }
    swap(shape.dims[first], shape.dims[second]);
    return shape;
}

/*  reshape 要求元素总数不变

    目标里允许有一个 -1, 用多项式整除求出它: 总数 / 其余各维之积.
    除不尽时, 全是常数就报错, 含变量则记为未知. */
Shape ShapeChecker::infer_reshape(const Value* x) {
    const Shape& source = x->ops[0]->shape;
    vector<Poly> dims;
    int hole = -1;
    for (size_t i = 1; i < x->ops.size(); ++i) {
        const Poly& dim = x->ops[i]->poly;
        const optional<long long> value = constant_of(dim);
        if (value && *value == -1) {
            if (hole >= 0) {
                fail(x->loc, "reshape 的目标形状里最多有一个 -1");
                return unknown_shape(true);
            }
            hole = i - 1;
        } else {
            require_positive(dim, x->loc, "reshape 的维度");
        }
        dims.push_back(dim);
    }

    if (!source.known) {
        if (hole >= 0) {
            dims[hole] = unknown_poly();
        }
        if (!source.quiet) {
            warn(x->loc, "reshape 前后元素总数不同");
        }
        return make_shape(dims);
    }

    const Poly total = product_of(source.dims);
    if (hole < 0) {
        const string message = "reshape 前后元素总数不同: " + format_shape(source) + " -> " +
                               format_shape(make_shape(dims));
        if (!require_equal(total, product_of(dims), x->loc, message)) {
            return unknown_shape(true);
        }
        return make_shape(dims);
    }

    dims[hole] = make_poly(1);
    const Poly rest = product_of(dims);
    const optional<Poly> quotient = divide_exact(total, rest);
    if (quotient) {
        dims[hole] = *quotient;
        return make_shape(dims);
    }
    const string message =
        "reshape 的 -1 无法整除: " + format_poly(total) + " / (" + format_poly(rest) + ")";
    if (constant_of(total) && constant_of(rest)) {
        fail(x->loc, message);
        return unknown_shape(true);
    }
    if (!source.quiet) {
        warn(x->loc, message);
    }
    dims[hole] = unknown_poly();
    return make_shape(dims);
}

/* flatten(x, axis): 从 axis 起的所有维合并成一维. */
Shape ShapeChecker::infer_flatten(const Value* x) {
    const Shape& shape = x->ops[0]->shape;
    if (!shape.known) {
        return shape;
    }
    const int axis = read_axis(x, 1, shape);
    if (axis < 0) {
        return unknown_shape(true);
    }

    Shape result = make_shape({shape.dims.begin(), shape.dims.begin() + axis});
    result.dims.push_back(product_of({shape.dims.begin() + axis, shape.dims.end()}));
    result.quiet = shape.quiet;
    return result;
}

Shape ShapeChecker::infer_concat(const Value* x) {
    const Shape& a = x->ops[0]->shape;
    const Shape& b = x->ops[1]->shape;
    const string both = "左 " + format_shape(a) + ", 右 " + format_shape(b);
    if (!a.known || !b.known) {
        const bool quiet = a.quiet || b.quiet;
        if (!quiet) {
            warn(x->loc, "concat 除拼接轴外各维不相等: " + both);
        }
        return unknown_shape(quiet);
    }
    if (a.dims.size() != b.dims.size()) {
        fail(x->loc, "concat 的两个张量维数不同: " + both);
        return unknown_shape(true);
    }

    const int axis = read_axis(x, 2, a);
    if (axis < 0) {
        return unknown_shape(true);
    }
    Shape result = a;
    for (int i = 0; i < (int)a.dims.size(); ++i) {
        if (i == axis) {
            result.dims[i] = a.dims[i] + b.dims[i];
        } else if (!require_equal(a.dims[i], b.dims[i], x->loc,
                                  "concat 除拼接轴外各维不相等: " + both)) {
            return unknown_shape(true);
        }
    }
    return result;
}

/* slice(x, axis, start, end): 取 [start, end), 要求 0 <= start < end <= 该维大小. */
Shape ShapeChecker::infer_slice(const Value* x) {
    Shape shape = x->ops[0]->shape;
    if (!shape.known) {
        return shape;
    }
    const int axis = read_axis(x, 1, shape);
    if (axis < 0) {
        return unknown_shape(true);
    }

    const Poly& start = x->ops[2]->poly;
    const Poly& end = x->ops[3]->poly;
    // 上下界统一交给值域分析检查, 避免在处理分支约束前误报.
    shape.dims[axis] = end - start;

    // 起点的值未知但终点写成 起点 + k 时, 宽度仍然恰好是 k, 例如随机位置的裁剪.
    const Value* first = x->ops[2];
    const Value* last = x->ops[3];
    if (shape.dims[axis].unknown && last->kind == ValueKind::INST && last->op == Opcode::ADD) {
        if (last->ops[0] == first) {
            shape.dims[axis] = last->ops[1]->poly;
        } else if (last->ops[1] == first) {
            shape.dims[axis] = last->ops[0]->poly;
        }
    }
    return shape;
}

/* 滑动窗口的输出尺寸: floor((输入 + 2*填充 - 核) / 步长) + 1. */
Poly ShapeChecker::window_size(const Value* x, const Poly& input, const Poly& kernel,
                               const Poly& stride, const Poly& padding) {
    const Poly slack = input + make_poly(2) * padding - kernel;
    const string message = x->builtin->name + " 的窗口 " + format_poly(kernel) +
                           " 大于填充后的输入 " + format_poly(input + make_poly(2) * padding);
    if (!input.unknown) {
        require_range(slack, x->loc, message);
    }
    return divide_floor(slack, stride) + make_poly(1);
}

/*  conv2d(x[N,C,H,W], w[O,C,K1,K2], 步长, 填充) 与 pool2d(x[N,C,H,W], 窗口, 步长). */
Shape ShapeChecker::infer_window(const Value* x) {
    const string& name = x->builtin->name;
    const bool conv = x->builtin->id == BuiltinId::CONV2D;
    const Shape& input = x->ops[0]->shape;
    const Poly& stride = x->ops[2]->poly;
    const Poly padding = conv ? x->ops[3]->poly : make_poly(0);
    require_positive(stride, x->loc, name + " 的步长");
    if (conv) {
        require_range(padding, x->loc, "conv2d 的填充是负数");
    }

    if (!require_rank(x, input, 4, name + " 的输入")) {
        return unknown_shape(input.known || input.quiet);
    }
    const optional<long long> step = constant_of(stride);
    if (step && *step < 1) {
        return unknown_shape(true);
    }

    Poly channels = input.dims[1];
    Poly height = x->ops[1]->poly;
    Poly width = height;
    if (conv) {
        const Shape& kernel = x->ops[1]->shape;
        if (!require_rank(x, kernel, 4, "conv2d 的卷积核")) {
            return unknown_shape(kernel.known || kernel.quiet);
        }
        const string message = "conv2d 的通道数不匹配: 输入 " + format_shape(input) + ", 卷积核 " +
                               format_shape(kernel);
        if (!require_equal(channels, kernel.dims[1], x->loc, message)) {
            return unknown_shape(true);
        }
        channels = kernel.dims[0];
        height = kernel.dims[2];
        width = kernel.dims[3];
    } else {
        require_positive(height, x->loc, name + " 的窗口");
    }

    const Poly out_height = window_size(x, input.dims[2], height, stride, padding);
    const Poly out_width = window_size(x, input.dims[3], width, stride, padding);
    return make_shape({input.dims[0], channels, out_height, out_width});
}

/* embedding(表[V, D], 下标[...]) 得到 [..., D]. 下标由值域分析检查. */
Shape ShapeChecker::infer_embedding(const Value* x) {
    const Shape& table = x->ops[0]->shape;
    Shape result = x->ops[1]->shape;
    if (!require_rank(x, table, 2, "embedding 的查找表")) {
        return unknown_shape(table.known || table.quiet);
    }
    if (result.known) {
        result.dims.push_back(table.dims[1]);
    }
    return result;
}

/* take_rows(x[B, V, D], 下标[B, S]): 每个批次各取自己的 S 行, 得到 [B, S, D]. */
Shape ShapeChecker::infer_take(const Value* x) {
    const Shape& rows = x->ops[0]->shape;
    const Shape& index = x->ops[1]->shape;
    const bool ranked = require_rank(x, rows, 3, "take_rows 的数据");
    if (!require_rank(x, index, 2, "take_rows 的下标") || !ranked) {
        return unknown_shape(rows.known || rows.quiet);
    }
    const string message =
        "take_rows 的批大小不同: 数据 " + format_shape(rows) + ", 下标 " + format_shape(index);
    if (!require_equal(rows.dims[0], index.dims[0], x->loc, message)) {
        return unknown_shape(true);
    }
    return make_shape({rows.dims[0], index.dims[1], rows.dims[2]});
}

/* replace_rows(表[V, ...], 下标[N], 新行[N, ...]): 返回换掉这些行之后的新表, 原表不变. */
Shape ShapeChecker::infer_replace(const Value* x) {
    const Shape& table = x->ops[0]->shape;
    const Shape& index = x->ops[1]->shape;
    const Shape& rows = x->ops[2]->shape;
    if (!require_rank(x, index, 1, "replace_rows 的下标") || !table.known) {
        return table;
    }
    if (table.dims.empty()) {
        fail(x->loc, "replace_rows 的表至少要有 1 维");
        return unknown_shape(true);
    }
    if (!require_rank(x, rows, table.dims.size(), "replace_rows 的新行")) {
        return table;
    }

    const string message = "replace_rows 的新行与表不匹配: 表 " + format_shape(table) + ", 下标 " +
                           format_shape(index) + ", 新行 " + format_shape(rows);
    for (size_t i = 0; i < table.dims.size(); ++i) {
        const Poly& want = i == 0 ? index.dims[0] : table.dims[i];
        if (!require_equal(rows.dims[i], want, x->loc, message)) {
            break;
        }
    }
    return table;
}

/* resize(x[N, C, H, W], H2, W2): 双线性缩放到 [N, C, H2, W2]. */
Shape ShapeChecker::infer_resize(const Value* x) {
    Shape shape = x->ops[0]->shape;
    if (!require_rank(x, shape, 4, "resize 的输入")) {
        return unknown_shape(shape.known || shape.quiet);
    }
    for (int i = 1; i <= 2; ++i) {
        require_positive(x->ops[i]->poly, x->loc, "resize 的目标大小");
        shape.dims[i + 1] = x->ops[i]->poly;
    }
    return shape;
}

/* cross_entropy(得分[N, C], 标签[N]) 得到标量. */
Shape ShapeChecker::infer_entropy(const Value* x) {
    const Shape& scores = x->ops[0]->shape;
    const Shape& labels = x->ops[1]->shape;
    const bool ranked = require_rank(x, scores, 2, "cross_entropy 的得分");
    if (require_rank(x, labels, 1, "cross_entropy 的标签") && ranked) {
        const string message = "cross_entropy 的样本数不同: 得分 " + format_shape(scores) +
                               ", 标签 " + format_shape(labels);
        require_equal(scores.dims[0], labels.dims[0], x->loc, message);
    }
    return make_shape({});
}

/* 由实参直接给出形状的算子. 数据集读取的第二个实参是样本数. */
Shape ShapeChecker::infer_create(const Value* x) {
    vector<Poly> dims;
    if (x->builtin->id == BuiltinId::CREATE || x->builtin->id == BuiltinId::LOAD) {
        // load 的第一个操作数是文件名.
        for (size_t i = x->builtin->id == BuiltinId::LOAD; i < x->ops.size(); ++i) {
            dims.push_back(x->ops[i]->poly);
        }
    } else {
        dims.push_back(x->ops[1]->poly);
    }
    for (const Poly& dim : dims) {
        require_positive(dim, x->loc, x->builtin->name + " 的维度");
    }

    if (x->builtin->id == BuiltinId::IMAGES) {
        dims.push_back(make_poly(1));
        dims.push_back(make_poly(28));
        dims.push_back(make_poly(28));
    }
    return make_shape(dims);
}

// ---------------------------------------------------------------- 入口

/* 检查一组维度里没有非正的常数, 用于权重形状和层实例的实参. */
void check_positive(const vector<Poly>& dims, SourceLoc loc, const string& what,
                    Diagnostics& diags) {
    for (const Poly& dim : dims) {
        const optional<long long> value = constant_of(dim);
        if (value && *value < 1) {
            diags.report_error(loc, what + " 的维度必须是正整数, 实际是 " + to_string(*value));
        }
    }
}

void check_shapes(Module* m, Diagnostics& diags) {
    for (const LayerInfo* layer : m->layers) {
        for (const WeightInfo& weight : layer->weights) {
            check_positive(weight.dims, weight.loc, "权重 " + weight.name, diags);
        }
        for (const InstanceInfo* inst : layer->instances) {
            check_positive(inst->args, inst->loc, "层实例 " + inst->name, diags);
        }
    }
    for (const InstanceInfo* inst : m->instances) {
        check_positive(inst->args, inst->loc, "层实例 " + inst->name, diags);
    }

    for (Function* f : m->funcs) {
        ShapeChecker checker(f, diags);
        checker.run(true);
    }
}

void refresh_shapes(Function* f) {
    Diagnostics ignored;
    ShapeChecker checker(f, ignored);
    checker.run(false);
}

void drop_asserts(Function* f) {
    for (BasicBlock* bb : f->blocks) {
        const vector<Value*> insts = bb->insts;
        for (Value* x : insts) {
            if (x->op == Opcode::ASSERT && x->proved) {
                replace_uses(x, x->ops[0]);
                erase_inst(x);
            }
        }
    }
}

#include "headers/algebra.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

#include "headers/ir_util.h"
using namespace std;

/* 能精确还原的最短写法, 并保证带小数点或指数, 这样在 Python 里仍是浮点数. */
string format_real(double value) {
    char buffer[64];
    for (int digits = 6; digits <= 17; ++digits) {
        snprintf(buffer, sizeof(buffer), "%.*g", digits, value);
        if (strtod(buffer, nullptr) == value) {
            break;
        }
    }
    string text = buffer;
    if (text.find_first_of(".e") == string::npos) {
        text += ".0";
    }
    return text;
}

bool calls_builtin(const Value* x, BuiltinId id) {
    return x->kind == ValueKind::INST && x->op == Opcode::BUILTIN && x->builtin->id == id;
}

/* 取数值常量的值, 整数与浮点都接受. 不是常量返回空. */
optional<double> number_of(const Value* v) {
    if (v->kind != ValueKind::CONST || v->type == IRType::TEXT) {
        return {};
    }
    return v->type == IRType::INT ? (double)v->number : v->real;
}

/* 浮点标量的常量折叠. 除以零或结果不是有限数时保留原指令, 让错误留在运行时. */
Value* fold_real(const Value* x) {
    const optional<double> a = number_of(x->ops[0]);
    const optional<double> b = x->ops.size() > 1 ? number_of(x->ops[1]) : a;
    if (!a || !b) {
        return nullptr;
    }

    double value = 0;
    switch (x->op) {
        case Opcode::TOFLOAT: value = *a; break;
        case Opcode::ADD: value = *a + *b; break;
        case Opcode::SUB: value = *a - *b; break;
        case Opcode::MUL: value = *a * *b; break;
        case Opcode::DIV:
            if (*b == 0) {
                return nullptr;
            }
            value = *a / *b;
            break;
        default: return nullptr;
    }
    if (!isfinite(value)) {
        return nullptr;
    }
    return make_real(value, format_real(value));
}

/* 读 transpose 的两个轴并规范成非负且有序, 便于比较. */
pair<long long, long long> transpose_axes(const Value* x) {
    const long long rank = x->shape.dims.size();
    long long first = constant_of(x->ops[1]->poly).value_or(0);
    long long second = constant_of(x->ops[2]->poly).value_or(0);
    first = first < 0 ? first + rank : first;
    second = second < 0 ? second + rank : second;
    return {min(first, second), max(first, second)};
}

/* 两个形状是否逐维证明相等. */
bool same_shape(const Shape& a, const Shape& b) {
    if (!a.known || !b.known || a.dims.size() != b.dims.size()) {
        return false;
    }
    for (size_t i = 0; i < a.dims.size(); ++i) {
        if (a.dims[i].unknown || a.dims[i] != b.dims[i]) {
            return false;
        }
    }
    return true;
}

/* 给新建的常量补上抽象值, 同一轮里后面的化简可能马上用到它. */
void prepare_constant(Value* v) {
    if (v->kind != ValueKind::CONST) {
        return;
    }
    v->reached = true;
    v->poly = v->type == IRType::INT ? make_poly(v->number) : unknown_poly();
}

/* 尝试把张量指令 x 化简成一个已有的值. 不能化简时返回空. reshape 合并会就地改写 x. */
Value* simplify_tensor(Value* x, bool& changed) {
    Value* source = x->ops.empty() ? nullptr : x->ops[0];

    if (x->op == Opcode::MUL || x->op == Opcode::DIV) {
        Value* other = x->ops[1];
        const optional<double> right = number_of(other);
        const optional<double> left = number_of(source);
        if (right && *right == 1) {
            return source;
        }
        if (x->op == Opcode::MUL && left && *left == 1) {
            return other;
        }
        return nullptr;
    }
    if (x->op != Opcode::BUILTIN || !x->shape.known) {
        return nullptr;
    }

    if (x->builtin->name == "relu" && source->op == Opcode::BUILTIN &&
        source->builtin->name == "relu") {
        return source;
    }

    if (x->builtin->id == BuiltinId::TRANSPOSE) {
        const pair<long long, long long> axes = transpose_axes(x);
        if (axes.first == axes.second) {
            return source;
        }
        if (calls_builtin(source, BuiltinId::TRANSPOSE) && transpose_axes(source) == axes) {
            return source->ops[0];
        }
    }

    if (x->builtin->id == BuiltinId::RESHAPE) {
        // 中间形状不影响结果, 直接从最初的张量变形. 目标含 -1 时也成立, 因为元素总数不变.
        if (calls_builtin(source, BuiltinId::RESHAPE)) {
            set_operand(x, 0, source->ops[0]);
            source = x->ops[0];
            changed = true;
        }
        if (same_shape(x->shape, source->shape)) {
            return source;
        }
    }
    return nullptr;
}

bool simplify_algebra(Function* f) {
    bool changed = false;
    for (BasicBlock* bb : f->blocks) {
        const vector<Value*> insts = bb->insts;
        for (Value* x : insts) {
            if (!is_pure(x)) {
                continue;
            }

            Value* result = nullptr;
            if (x->type == IRType::INT && constant_of(x->poly)) {
                result = make_number(*constant_of(x->poly));
            } else if (x->op == Opcode::CMP && x->pred == CmpPred::NE &&
                       x->ops[1]->kind == ValueKind::CONST && x->ops[1]->number == 0) {
                // 短路求值会产生 "比较结果 != 0", 比较结果本身就是 0 或 1.
                const Value* inner = x->ops[0];
                const bool truth = inner->kind == ValueKind::INST &&
                                   (inner->op == Opcode::CMP || inner->op == Opcode::NOT);
                result = truth && x->ops[1]->type == IRType::INT ? x->ops[0] : nullptr;
            } else if (x->type == IRType::FLOAT && x->op != Opcode::PHI &&
                       x->op != Opcode::BUILTIN) {
                result = fold_real(x);
            } else if (x->type == IRType::TENSOR || x->type == IRType::INDEX) {
                result = simplify_tensor(x, changed);
            }

            if (result != nullptr) {
                prepare_constant(result);
                replace_uses(x, result);
                erase_inst(x);
                changed = true;
            }
        }
    }
    return changed;
}

// ---------------------------------------------------------------- 矩阵链重排

/* 按从左到右的顺序展开一串矩阵乘的叶子. 只展开同一块内仅用一次的中间结果, 否则重排会重复计算. */
void collect_leaves(Value* x, const Value* root, vector<Value*>& leaves) {
    const bool inner =
        x->kind == ValueKind::INST && x->op == Opcode::MATMUL && x->parent == root->parent;
    if (x != root && (!inner || x->users.size() != 1)) {
        leaves.push_back(x);
        return;
    }
    collect_leaves(x->ops[0], root, leaves);
    collect_leaves(x->ops[1], root, leaves);
}

/* 一次矩阵乘的乘加次数: 结果元素数乘以内维. */
Poly product_cost(const Value* x) {
    const Shape& left = x->ops[0]->shape;
    if (!x->shape.known || !left.known) {
        return unknown_poly();
    }
    Poly cost = left.dims.back();
    for (const Poly& dim : x->shape.dims) {
        cost = cost * dim;
    }
    return cost;
}

/* 展开的这串矩阵乘现在的总代价. */
Poly chain_cost(const Value* x, const set<const Value*>& leaves) {
    if (leaves.count(x) != 0) {
        return make_poly(0);
    }
    return product_cost(x) + chain_cost(x->ops[0], leaves) + chain_cost(x->ops[1], leaves);
}

bool proved_less(const Poly& a, const Poly& b) {
    Assignment witness;
    return prove_nonneg(b - a - make_poly(1), witness) == Verdict::PROVED;
}

/*  区间动态规划的表.
    cost[i][j] 是把第 i 到第 j 个矩阵乘起来的最小代价, cut[i][j] 是最后一次乘的切分点. */
struct ChainTable {
    vector<vector<Poly>> cost;
    vector<vector<int>> cut;
};

/*  矩阵链动态规划. bounds[i] 与 bounds[i+1] 是第 i 个矩阵的行数与列数.
    两个候选代价比较不出大小时返回 false. */
bool solve_chain(const vector<Poly>& bounds, ChainTable& table) {
    const int n = bounds.size() - 1;
    table.cost.assign(n, vector<Poly>(n));
    table.cut.assign(n, vector<int>(n, -1));

    for (int span = 1; span < n; ++span) {
        for (int i = 0; i + span < n; ++i) {
            const int j = i + span;
            for (int k = i; k < j; ++k) {
                const Poly last = bounds[i] * bounds[k + 1] * bounds[j + 1];
                const Poly candidate = table.cost[i][k] + table.cost[k + 1][j] + last;
                if (table.cut[i][j] < 0 || proved_less(candidate, table.cost[i][j])) {
                    table.cost[i][j] = candidate;
                    table.cut[i][j] = k;
                } else if (candidate != table.cost[i][j] &&
                           !proved_less(table.cost[i][j], candidate)) {
                    return false;
                }
            }
        }
    }
    return true;
}

/* 按切分表在 root 之前重新生成矩阵乘, 返回整段的结果. */
Value* build_chain(Function* f, Value* root, const vector<Value*>& leaves, const ChainTable& table,
                   int i, int j) {
    if (i == j) {
        return leaves[i];
    }
    const int k = table.cut[i][j];
    Value* left = build_chain(f, root, leaves, table, i, k);
    Value* right = build_chain(f, root, leaves, table, k + 1, j);
    Value* product = make_inst(Opcode::MATMUL, IRType::TENSOR, f, "");
    product->loc = root->loc;
    add_operand(product, left);
    add_operand(product, right);
    insert_before(root->parent, root, product);
    return product;
}

bool reorder_chain(Function* f, Value* root) {
    vector<Value*> leaves;
    collect_leaves(root, root, leaves);
    if (leaves.size() < 3) {
        return false;
    }

    // 只有最左边的矩阵可以带批维度, 批维度并进它的行数. 其余必须正好 2 维.
    vector<Poly> bounds;
    for (size_t i = 0; i < leaves.size(); ++i) {
        const Shape& shape = leaves[i]->shape;
        if (!shape.known || shape.dims.size() < 2 || (i > 0 && shape.dims.size() != 2)) {
            return false;
        }
        if (i == 0) {
            Poly rows = make_poly(1);
            for (size_t k = 0; k + 1 < shape.dims.size(); ++k) {
                rows = rows * shape.dims[k];
            }
            bounds.push_back(rows);
        }
        bounds.push_back(shape.dims.back());
    }
    for (const Poly& bound : bounds) {
        if (bound.unknown) {
            return false;
        }
    }

    ChainTable table;
    if (!solve_chain(bounds, table)) {
        return false;
    }
    const int last = leaves.size() - 1;
    const Poly current = chain_cost(root, {leaves.begin(), leaves.end()});
    if (!proved_less(table.cost[0][last], current)) {
        return false;
    }

    Value* rebuilt = build_chain(f, root, leaves, table, 0, last);
    replace_uses(root, rebuilt);
    erase_inst(root);
    return true;
}

bool reorder_chains(Function* f) {
    for (BasicBlock* bb : f->blocks) {
        const vector<Value*> insts = bb->insts;
        for (Value* x : insts) {
            if (x->op != Opcode::MATMUL) {
                continue;
            }
            // 只从最外层的矩阵乘开始, 避免对同一串重复求解.
            const bool nested = x->users.size() == 1 && x->users[0]->op == Opcode::MATMUL &&
                                x->users[0]->parent == bb;
            if (!nested && reorder_chain(f, x)) {
                // 新指令还没有形状, 交给调用方重新分析后再处理下一串.
                return true;
            }
        }
    }
    return false;
}

// ---------------------------------------------------------------- 分支与统计

bool fold_branches(Function* f) {
    set<const BasicBlock*> follows;
    for (const BasicBlock* bb : f->blocks) {
        follows.insert(bb->follow);
    }

    bool changed = false;
    for (BasicBlock* bb : f->blocks) {
        Value* fork = terminator(bb);
        // 目标里有循环出口的是循环条件, 折叠它会破坏循环标记.
        if (fork->op != Opcode::CONDBR || fork->ops[0]->kind != ValueKind::CONST ||
            follows.count(fork->blocks[1]) != 0) {
            continue;
        }

        const bool taken = fork->ops[0]->number != 0;
        BasicBlock* target = fork->blocks[taken ? 0 : 1];
        BasicBlock* other = fork->blocks[taken ? 1 : 0];
        drop_edge(other, bb);
        remove_user(fork->ops[0], fork);
        fork->ops.clear();
        fork->op = Opcode::BR;
        fork->blocks = {target};
        fork->merge = nullptr;
        changed = true;
    }

    if (changed) {
        prune_blocks(f);
        for (BasicBlock* bb : f->blocks) {
            simplify_phis(bb);
        }
    }
    return changed;
}

Poly matmul_cost(const Function* f) {
    Poly total = make_poly(0);
    for (const BasicBlock* bb : f->blocks) {
        for (const Value* x : bb->insts) {
            if (x->op == Opcode::MATMUL) {
                total = total + product_cost(x);
            }
        }
    }
    return total;
}

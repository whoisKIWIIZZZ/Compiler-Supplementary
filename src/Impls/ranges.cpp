#include "headers/ranges.h"
#include "headers/ir_util.h"
#include "headers/shape_rules.h"

#include <algorithm>

namespace {
// 闭区间. 未知下端/上端分别表示负/正无穷, 不可达用缺失的 CFG 边表示.
// 端点沿用形状分析的多项式, 因而能表达 [0,N-1] 而无需猜测 N 的值.
struct Range {
    Poly lo = unknown_poly(), hi = unknown_poly();

    bool operator==(const Range& r) const {
        return lo == r.lo && hi == r.hi;
    }
};

using State = map<Value*, Range>;
using Bindings = map<string, Poly>;

Range exact(Poly p) {
    return {p, p};
}

string show(const Range& r) {
    return "[" + format_poly(r.lo) + ", " + format_poly(r.hi) + "]";
}

bool le(const Poly& a, const Poly& b) {
    if (a.unknown || b.unknown) return false;
    Assignment witness;
    return prove_nonneg(b - a, witness) == Verdict::PROVED;
}

Poly lower(const Poly& a, const Poly& b) {
    if (le(a, b)) return a;
    if (le(b, a)) return b;
    return unknown_poly();
}

Poly upper(const Poly& a, const Poly& b) {
    if (le(a, b)) return b;
    if (le(b, a)) return a;
    return unknown_poly();
}

Range join(Range a, Range b) {
    return {lower(a.lo, b.lo), upper(a.hi, b.hi)};
}

Range mul(Range a, Range b) {
    Range r = exact(a.lo * b.lo);
    for (auto p : {a.lo * b.hi, a.hi * b.lo, a.hi * b.hi})
        r = join(r, exact(p));
    return r;
}

struct Check {
    Value* site;
    string status, message;
    vector<SourceLoc> calls;
};

// 每种实参上下界及维度绑定对应一份函数摘要. 只存稳定后的返回范围与检查,
// 不把某个调用点的特殊结论写回共享 IR.
struct Summary {
    optional<Range> result;
    vector<Check> checks;
    string listing;
    vector<const Summary*> children;
};

struct Context {
    Bindings dims;
    State args;

    Poly apply(const Poly& p) const {
        return substitute(p, dims);
    }

    string key() const {
        string key;
        for (auto& [name, p] : dims)
            key += name + "=" + format_poly(p) + ";";
        for (auto& [v, r] : args)
            key += v->name + ":" + show(r) + ";";
        return key;
    }
};

struct Analysis {
    map<pair<Function*, string>, Summary> cache;
    set<Function*> active;
    bool list_values = false;
    const Summary& analyze(Function* f, const Context& ctx);
};

class Flow {
    Analysis& analysis;
    Function* f;
    const Context& ctx;
    map<pair<BasicBlock*, BasicBlock*>, State> edges;
    map<BasicBlock*, State> inputs;
    Summary summary;

    Range get(Value* v, const State& s) const {
        auto it = s.find(v);
        if (it != s.end()) return it->second;
        if (v->kind == ValueKind::CONST) return exact(make_poly(v->number));
        if (v->type == IRType::INT && v->reached) return exact(ctx.apply(v->poly));
        return {};
    }

    Poly dim(Value* tensor, long long axis) const {
        const Shape& shape = tensor->shape;
        if (!shape.known) return unknown_poly();
        if (axis < 0) axis += static_cast<long long>(shape.dims.size());
        if (axis < 0 || size_t(axis) >= shape.dims.size()) return unknown_poly();
        return ctx.apply(shape.dims[axis]);
    }

    const Summary& call(Value* x, const State& s) {
        Context child;
        child.dims = call_bindings(x);
        for (auto& [name, p] : child.dims)
            p = ctx.apply(p);
        for (size_t i = 0; i < x->ops.size(); ++i) {
            Value* formal = x->callee->args[i];
            if (formal->type == IRType::INT || formal->type == IRType::INDEX) {
                Range r = get(x->ops[i], s);
                child.args[formal] = r;
                if (x->callee->dim_args[i] && r.lo == r.hi) child.dims[formal->hint] = r.lo;
            }
        }
        return analysis.analyze(x->callee, child);
    }

    Range transfer(Value* x, const State& s) {
        auto arg = [&](int i) { return get(x->ops[i], s); };
        if (x->op == Opcode::CALL) return call(x, s).result.value_or(Range{});
        if (x->op == Opcode::ASSERT) return arg(0);
        if (x->type == IRType::INT && !x->poly.unknown) return exact(ctx.apply(x->poly));
        switch (x->op) {
            case Opcode::CMP:
            case Opcode::NOT: return {make_poly(0), make_poly(1)};
            case Opcode::ADD: return {arg(0).lo + arg(1).lo, arg(0).hi + arg(1).hi};
            case Opcode::SUB: return {arg(0).lo - arg(1).hi, arg(0).hi - arg(1).lo};
            case Opcode::MUL: return mul(arg(0), arg(1));
            case Opcode::BUILTIN: {
                auto id = x->builtin->id;
                if (id == BuiltinId::LABELS) return {make_poly(0), make_poly(9)};
                if (id == BuiltinId::RANDINT) return {arg(0).lo, arg(1).hi - make_poly(1)};
                if (x->builtin->name == "argmax" || x->builtin->name == "argsort") {
                    auto axis = constant_of(x->ops[1]->poly);
                    if (axis) return {make_poly(0), dim(x->ops[0], *axis) - make_poly(1)};
                }
                if (x->type == IRType::INDEX &&
                    (id == BuiltinId::RESHAPE || id == BuiltinId::SLICE ||
                     id == BuiltinId::FLATTEN || id == BuiltinId::TRANSPOSE))
                    return arg(0);
                break;
            }
            default: break;
        }
        return {};
    }

    // 将比较统一成 a + gap <= b, 同时缩小两个操作数的区间.
    bool refine(State& s, Value* test, bool yes) {
        if (test->type != IRType::INT) return true;
        Range cond = get(test, s);
        if (auto n = constant_of(cond.lo); n && cond.lo == cond.hi) return (*n != 0) == yes;
        if (test->op == Opcode::NOT) return refine(s, test->ops[0], !yes);
        if (test->op != Opcode::CMP) return true;
        Value *a = test->ops[0], *b = test->ops[1];
        if (a->type != IRType::INT || b->type != IRType::INT) return true;
        auto constrain = [&](Value* left, Value* right, int gap) {
            Range l = get(left, s), r = get(right, s);
            Poly maxLeft = r.hi - make_poly(gap), minRight = l.lo + make_poly(gap);
            if (le(maxLeft + make_poly(1), l.lo)) return false;
            if (!maxLeft.unknown && !le(l.hi, maxLeft)) l.hi = maxLeft;
            if (!minRight.unknown && !le(minRight, r.lo)) r.lo = minRight;
            if (left->kind != ValueKind::CONST) s[left] = l;
            if (right->kind != ValueKind::CONST) s[right] = r;
            return true;
        };
        CmpPred p = test->pred;
        if (p == CmpPred::EQ || p == CmpPred::NE) {
            if ((p == CmpPred::EQ) != yes) return true;
            return constrain(a, b, 0) && constrain(b, a, 0);
        }
        if (p == CmpPred::GT || p == CmpPred::GE) swap(a, b);
        if (!yes) swap(a, b);
        return constrain(a, b, (p == CmpPred::LT || p == CmpPred::GT) == yes);
    }

    // 先在前驱边上读取 phi 操作数, 再并行写入结果. 交汇只保留共同可用的事实.
    optional<State> incoming(BasicBlock* bb) {
        if (bb == f->blocks.front()) return ctx.args;
        optional<State> in;
        for (auto* pred : predecessors(bb)) {
            auto it = edges.find({pred, bb});
            if (it == edges.end()) continue;
            State path = it->second;
            for (auto* x : bb->insts) {
                if (x->op != Opcode::PHI) break;
                auto pos = find(x->blocks.begin(), x->blocks.end(), pred);
                if (pos != x->blocks.end())
                    path[x] = get(x->ops[pos - x->blocks.begin()], it->second);
            }
            if (!in) in = std::move(path);
            else {
                for (auto i = in->begin(); i != in->end();) {
                    if (!path.count(i->first)) i = in->erase(i);
                    else {
                        i->second = join(i->second, path.at(i->first));
                        ++i;
                    }
                }
            }
        }
        // 循环头向外扩张的端点拓宽到无穷; 循环体再由条件边收窄.
        if (in && bb->loop && inputs.count(bb)) {
            const State& old = inputs.at(bb);
            for (auto& [v, r] : *in)
                if (old.count(v)) {
                    const Range& prev = old.at(v);
                    if (prev.lo != r.lo) r.lo = unknown_poly();
                    if (prev.hi != r.hi) r.hi = unknown_poly();
                }
        }
        return in;
    }

    void check(Value* x, const State& s);
    void block(BasicBlock* bb, State state, bool report);

  public:
    Flow(Analysis& a, Function* fn, const Context& c) : analysis(a), f(fn), ctx(c) {}

    Summary run() {
        auto order = build_dominators(f).order;
        bool changed = true;
        while (changed) {
            changed = false;
            for (BasicBlock* bb : order) {
                auto in = incoming(bb);
                if (!in || (inputs.count(bb) && inputs.at(bb) == *in)) continue;
                inputs[bb] = *in;
                block(bb, *in, false);
                changed = true;
            }
        }
        for (auto* bb : order)
            if (inputs.count(bb)) block(bb, inputs.at(bb), true);
        return std::move(summary);
    }
};

void Flow::check(Value* x, const State& s) {
    BuiltinId id = x->builtin->id;
    bool safe = false, invalid = false;
    string detail;
    const Poly zero = make_poly(0), one = make_poly(1);
    if (id == BuiltinId::EMBEDDING || id == BuiltinId::CROSS_ENTROPY || id == BuiltinId::TAKE ||
        id == BuiltinId::REPLACE) {
        Range r = get(x->ops[1], s);
        const bool rows = id == BuiltinId::EMBEDDING || id == BuiltinId::REPLACE;
        Poly n = dim(x->ops[0], rows ? 0 : 1);
        safe = le(zero, r.lo) && le(r.hi + one, n);
        invalid = le(n, r.lo) || le(r.hi + one, zero);
        detail = "下标值域 " + show(r) + ", 合法范围 " + show({zero, n - one});
    } else if (id == BuiltinId::SLICE) {
        auto axis = constant_of(x->ops[1]->poly);
        if (!axis) return;
        Poly n = dim(x->ops[0], *axis);
        Range start = get(x->ops[2], s), end = get(x->ops[3], s);
        // 除符号界以外, 还可以利用守卫 N >= k 或 size(x,axis) >= k.
        bool fits = le(end.hi, n), exceeds = le(n + one, end.lo);
        for (auto& [v, r] : s) {
            if (!n.unknown && v->type == IRType::INT && ctx.apply(v->poly) == n) {
                fits |= le(end.hi, r.lo);
                exceeds |= le(r.hi + one, end.lo);
            }
        }
        // i 与 i+k 不是独立的两个区间, 差值恰为 k.
        Value *a = x->ops[2], *b = x->ops[3];
        Range width = {end.lo - start.hi, end.hi - start.lo};
        Poly delta = ctx.apply(b->poly - a->poly);
        if (!delta.unknown) width = exact(delta);
        else if (a == b) width = exact(zero);
        else if (b->kind == ValueKind::INST && b->op == Opcode::ADD) {
            if (b->ops[0] == a) width = get(b->ops[1], s);
            if (b->ops[1] == a) width = get(b->ops[0], s);
        }
        safe = le(zero, start.lo) && le(one, width.lo) && fits;
        invalid = le(start.hi + one, zero) || le(width.hi, zero) || exceeds;
        detail = "起点 " + show(start) + ", 终点 " + show(end) +
                 ", 要求 0 <= start < end <= " + format_poly(n);
    } else return;
    string status = safe ? "SAFE" : invalid ? "UNSAFE" : "MAY_FAIL";
    string reason = safe ? " 安全" : invalid ? " 越界" : " 可能越界";
    if (!safe && id == BuiltinId::SLICE) reason += "或范围为空";
    reason += ": ";
    summary.checks.push_back({x, status, x->builtin->name + reason + detail, {}});
}

void Flow::block(BasicBlock* bb, State state, bool report) {
    for (Value* x : bb->insts) {
        if (x->type == IRType::INT || x->type == IRType::INDEX) {
            if (x->op != Opcode::PHI) state[x] = transfer(x, state);
            if (report && analysis.list_values)
                summary.listing += "  %" + x->name + " : " + show(get(x, state)) + "\n";
        }
        if (!report) continue;
        if (x->op == Opcode::BUILTIN) check(x, state);
        if (x->op == Opcode::CALL) {
            const auto& child = call(x, state);
            summary.children.push_back(&child);
            for (Check c : child.checks) {
                c.calls.push_back(x->loc);
                summary.checks.push_back(std::move(c));
            }
        }
        if (x->op == Opcode::RET && !x->ops.empty()) {
            Range r = get(x->ops[0], state);
            summary.result = summary.result ? join(*summary.result, r) : r;
        }
    }
    if (report) return;
    Value* term = bb->insts.back();
    for (size_t i = 0; i < term->blocks.size(); ++i) {
        State path = state;
        if (term->op == Opcode::CONDBR && !refine(path, term->ops[0], i == 0)) continue;
        edges[{bb, term->blocks[i]}] = std::move(path);
    }
}

const Summary& Analysis::analyze(Function* f, const Context& ctx) {
    static const Summary unknown;
    if (active.count(f)) return unknown; // 递归回边不假设返回值范围
    auto key = make_pair(f, ctx.key());
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    active.insert(f);
    auto result = Flow(*this, f, ctx).run();
    active.erase(f);
    return cache.emplace(key, std::move(result)).first->second;
}
} // namespace

void check_ranges(Module* module, Diagnostics& diags, const SourceManager& sources,
                  ostream* report, bool list_values) {
    Analysis analysis;
    analysis.list_values = list_values;
    map<string, int> counts;
    set<const Summary*> used;
    set<Function*> called;
    for (auto* f : module->funcs)
        for (auto* bb : f->blocks)
            for (auto* x : bb->insts)
                if (x->op == Opcode::CALL) called.insert(x->callee);

    auto inspect = [&](Function* f) {
        const auto& result = analysis.analyze(f, {});
        vector<const Summary*> pending{&result};
        while (!pending.empty()) {
            auto* next = pending.back();
            pending.pop_back();
            if (used.insert(next).second)
                pending.insert(pending.end(), next->children.begin(), next->children.end());
        }
        for (auto& c : result.checks) {
            ++counts[c.status];
            SourceLoc site = c.site->loc;
            string msg = c.message;
            for (SourceLoc call : c.calls) {
                msg += "; 检查位置 " + sources.location(site);
                site = call;
            }
            if (report) *report << sources.location(site) << " " << c.status << " " << msg << '\n';
            if (c.status == "UNSAFE") diags.report_error(site, msg);
            if (c.status == "MAY_FAIL") diags.report_warning(site, msg);
        }
    };
    for (auto* f : module->funcs)
        if (!called.count(f) || f->name == "main") inspect(f);
    // 无外部调用者的递归分量、不可达调用目标也保留独立检查.
    for (auto* f : module->funcs) {
        auto it = analysis.cache.lower_bound({f, ""});
        while (it != analysis.cache.end() && it->first.first == f && !used.count(&it->second))
            ++it;
        if (it == analysis.cache.end() || it->first.first != f) inspect(f);
    }
    if (report) {
        *report << "SAFE=" << counts["SAFE"] << " MAY_FAIL=" << counts["MAY_FAIL"]
                << " UNSAFE=" << counts["UNSAFE"] << '\n';
        if (list_values) {
            for (auto* f : module->funcs) {
                for (auto it = analysis.cache.lower_bound({f, ""});
                     it != analysis.cache.end() && it->first.first == f; ++it) {
                    if (used.count(&it->second))
                        *report << "function " << sources.display(f->name) << "("
                                << it->first.second << "):\n"
                                << it->second.listing;
                }
            }
        }
    }
}

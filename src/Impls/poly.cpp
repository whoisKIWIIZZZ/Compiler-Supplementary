#include "headers/poly.h"

#include <algorithm>
#include <functional>

using namespace std;

/* 取整原子的登记表: 原子名字 -> (被除式, 除式). 名字由内容决定, 相同内容只有一份. */
map<string, pair<Poly, Poly>> floor_atoms;

bool MonomialLess::operator()(const Monomial& a, const Monomial& b) const {
    if (a.size() != b.size()) {
        return a.size() < b.size();
    }
    return a < b;
}

bool Poly::operator==(const Poly& other) const {
    return unknown == other.unknown && terms == other.terms;
}

bool Poly::operator!=(const Poly& other) const {
    return !(*this == other);
}

Poly make_poly(long long value) {
    Poly p;
    if (value != 0) {
        p.terms[{}] = value;
    }
    return p;
}

Poly make_symbol(const string& name) {
    Poly p;
    p.terms[{name}] = 1;
    return p;
}

Poly unknown_poly() {
    Poly p;
    p.unknown = true;
    return p;
}

optional<long long> constant_of(const Poly& p) {
    if (p.unknown) {
        return {};
    }
    if (p.terms.empty()) {
        return 0;
    }
    if (p.terms.size() == 1 && p.terms.begin()->first.empty()) {
        return p.terms.begin()->second;
    }
    return {};
}

/* 把 coef 倍的单项式累加进 p, 系数归零时删掉该项以保持标准形. 溢出时 p 变成未知. */
void add_term(Poly& p, const Monomial& m, long long coef) {
    long long sum = 0;
    if (__builtin_add_overflow(p.terms[m], coef, &sum)) {
        p = unknown_poly();
        return;
    }

    if (sum == 0) {
        p.terms.erase(m);
    } else {
        p.terms[m] = sum;
    }
}

Poly operator+(const Poly& a, const Poly& b) {
    if (a.unknown || b.unknown) {
        return unknown_poly();
    }

    Poly sum = a;
    for (const auto& [monomial, coef] : b.terms) {
        add_term(sum, monomial, coef);
        if (sum.unknown) {
            return sum;
        }
    }
    return sum;
}

Poly operator-(const Poly& a, const Poly& b) {
    return a + make_poly(-1) * b;
}

Poly operator*(const Poly& a, const Poly& b) {
    if (a.unknown || b.unknown) {
        return unknown_poly();
    }

    Poly product;
    for (const auto& [left, left_coef] : a.terms) {
        for (const auto& [right, right_coef] : b.terms) {
            Monomial merged = left;
            merged.insert(merged.end(), right.begin(), right.end());
            sort(merged.begin(), merged.end());

            long long coef = 0;
            if (__builtin_mul_overflow(left_coef, right_coef, &coef)) {
                return unknown_poly();
            }
            add_term(product, merged, coef);
            if (product.unknown) {
                return product;
            }
        }
    }
    return product;
}

/* 单项式除法 a / b, 即多重集相减. b 不是 a 的子集时返回空. */
optional<Monomial> divide_monomial(const Monomial& a, const Monomial& b) {
    if (!includes(a.begin(), a.end(), b.begin(), b.end())) {
        return {};
    }
    Monomial rest;
    set_difference(a.begin(), a.end(), b.begin(), b.end(), back_inserter(rest));
    return rest;
}

optional<Poly> divide_exact(const Poly& a, const Poly& b) {
    if (a.unknown || b.unknown || b.terms.empty()) {
        return {};
    }

    const Monomial lead = b.terms.rbegin()->first;
    const long long lead_coef = b.terms.rbegin()->second;
    Poly quotient;
    Poly rest = a;

    // 每轮消掉 rest 的最高项, 最高项在分次字典序下严格下降, 所以一定终止.
    while (!rest.terms.empty()) {
        const long long coef = rest.terms.rbegin()->second;
        optional<Monomial> monomial = divide_monomial(rest.terms.rbegin()->first, lead);
        if (!monomial || coef % lead_coef != 0) {
            return {};
        }

        Poly step;
        step.terms[*monomial] = coef / lead_coef;
        quotient = quotient + step;
        rest = rest - step * b;
        if (rest.unknown || quotient.unknown) {
            return {};
        }
    }
    return quotient;
}

/* 整数向下取整除法, 与 Python 的 // 一致. */
long long floor_divide(long long a, long long b) {
    long long q = a / b;
    if (a % b != 0 && (a < 0) != (b < 0)) {
        --q;
    }
    return q;
}

Poly divide_floor(const Poly& a, const Poly& b) {
    if (a.unknown || b.unknown || b.terms.empty()) {
        return unknown_poly();
    }
    if (optional<Poly> exact = divide_exact(a, b)) {
        return *exact;
    }

    // 除数是常数 c 时, 先把系数能被 c 整除的项提到外面.
    Poly outside;
    Poly inside = a;
    optional<long long> divisor = constant_of(b);
    if (divisor && *divisor > 0) {
        inside = Poly();
        for (const auto& [monomial, coef] : a.terms) {
            long long quotient = floor_divide(coef, *divisor);
            long long rest = coef - quotient * *divisor;
            add_term(outside, monomial, quotient);
            add_term(inside, monomial, rest);
        }
        // 余下只有常数且小于 c, 取整后为 0.
        if (constant_of(inside)) {
            return outside;
        }
    }

    string name = "((" + format_poly(inside) + ") // ";
    if (constant_of(b)) {
        name += format_poly(b) + ")";
    } else {
        name += "(" + format_poly(b) + "))";
    }
    floor_atoms[name] = {inside, b};
    return outside + make_symbol(name);
}

Poly substitute(const Poly& p, const map<string, Poly>& bindings) {
    if (p.unknown) {
        return p;
    }

    Poly result;
    for (const auto& [monomial, coef] : p.terms) {
        Poly term = make_poly(coef);
        for (const string& name : monomial) {
            auto atom = floor_atoms.find(name);
            auto bound = bindings.find(name);
            if (atom != floor_atoms.end()) {
                // 先拷贝再递归, 递归会往登记表里插新原子.
                pair<Poly, Poly> parts = atom->second;
                term = term * divide_floor(substitute(parts.first, bindings),
                                           substitute(parts.second, bindings));
            } else if (bound != bindings.end()) {
                term = term * bound->second;
            } else {
                term = term * make_symbol(name);
            }
        }
        result = result + term;
    }
    return result;
}

void collect_symbols(const Poly& p, set<string>& out) {
    for (const auto& item : p.terms) {
        for (const string& name : item.first) {
            auto atom = floor_atoms.find(name);
            if (atom == floor_atoms.end()) {
                out.insert(name);
                continue;
            }
            collect_symbols(atom->second.first, out);
            collect_symbols(atom->second.second, out);
        }
    }
}

optional<long long> evaluate(const Poly& p, const Assignment& values) {
    if (p.unknown) {
        return {};
    }

    long long total = 0;
    for (const auto& [monomial, coef] : p.terms) {
        long long term = coef;
        for (const string& name : monomial) {
            long long factor = 0;
            auto atom = floor_atoms.find(name);
            if (atom != floor_atoms.end()) {
                optional<long long> a = evaluate(atom->second.first, values);
                optional<long long> b = evaluate(atom->second.second, values);
                if (!a || !b || *b == 0) {
                    return {};
                }
                factor = floor_divide(*a, *b);
            } else {
                auto value = values.find(name);
                if (value == values.end()) {
                    return {};
                }
                factor = value->second;
            }
            if (__builtin_mul_overflow(term, factor, &term)) {
                return {};
            }
        }
        if (__builtin_add_overflow(total, term, &total)) {
            return {};
        }
    }
    return total;
}

bool has_atom(const Poly& p) {
    for (const auto& item : p.terms) {
        for (const string& name : item.first) {
            if (floor_atoms.count(name) != 0) {
                return true;
            }
        }
    }
    return false;
}

/*  枚举两式变量的小取值, 直到 accept(a 的值, b 的值) 为真

    过程: 把取值组合看成混合进制数逐个加一, 最多试 4096 组.
    输出: 找到时写入 witness 并返回 true. 找不到不代表不存在. */
bool search_witness(const Poly& a, const Poly& b,
                    const function<bool(long long, long long)>& accept, Assignment& witness) {
    static const vector<long long> candidates = {2, 3, 1, 5, 4, 7, 64};
    set<string> names;
    collect_symbols(a, names);
    collect_symbols(b, names);
    const vector<string> order(names.begin(), names.end());
    vector<size_t> digits(order.size(), 0);

    for (int round = 0; round < 4096; ++round) {
        Assignment values;
        for (size_t i = 0; i < order.size(); ++i) {
            values[order[i]] = candidates[digits[i]];
        }

        optional<long long> left = evaluate(a, values);
        optional<long long> right = evaluate(b, values);
        if (left && right && accept(*left, *right)) {
            witness = values;
            return true;
        }

        // 进位; 最高位也溢出时说明全部枚举完了.
        size_t i = 0;
        while (i < digits.size() && digits[i] + 1 == candidates.size()) {
            digits[i] = 0;
            ++i;
        }
        if (i == digits.size()) {
            return false;
        }
        ++digits[i];
    }
    return false;
}

Verdict compare_equal(const Poly& a, const Poly& b, Assignment& witness) {
    if (a.unknown || b.unknown) {
        return Verdict::UNKNOWN;
    }
    if (a == b) {
        return Verdict::PROVED;
    }

    auto differ = [](long long x, long long y) { return x != y; };
    if (search_witness(a, b, differ, witness)) {
        return Verdict::REFUTED;
    }
    if (!has_atom(a) && !has_atom(b)) {
        return Verdict::REFUTED;
    }
    return Verdict::UNKNOWN;
}

bool find_conflict(const Poly& a, const Poly& b, Assignment& witness) {
    if (a.unknown || b.unknown) {
        return false;
    }
    auto conflict = [](long long x, long long y) { return x != y && x != 1 && y != 1; };
    return search_witness(a, b, conflict, witness);
}

Verdict prove_nonneg(const Poly& p, Assignment& witness) {
    if (p.unknown) {
        return Verdict::UNKNOWN;
    }

    auto negative = [](long long x, long long) { return x < 0; };
    if (search_witness(p, make_poly(0), negative, witness)) {
        return Verdict::REFUTED;
    }
    if (has_atom(p)) {
        return Verdict::UNKNOWN;
    }

    set<string> names;
    collect_symbols(p, names);
    map<string, Poly> shifted;
    for (const string& name : names) {
        shifted[name] = make_symbol(name) + make_poly(1);
    }
    for (const auto& item : substitute(p, shifted).terms) {
        if (item.second < 0) {
            return Verdict::UNKNOWN;
        }
    }
    return Verdict::PROVED;
}

string format_poly(const Poly& p) {
    if (p.unknown) {
        return "?";
    }
    if (p.terms.empty()) {
        return "0";
    }

    // 从最高次项写起.
    string text;
    for (auto it = p.terms.rbegin(); it != p.terms.rend(); ++it) {
        long long coef = it->second;
        if (!text.empty()) {
            text += coef < 0 ? " - " : " + ";
            coef = coef < 0 ? -coef : coef;
        }

        string factors;
        for (const string& name : it->first) {
            factors += factors.empty() ? name : "*" + name;
        }
        if (factors.empty()) {
            text += to_string(coef);
        } else if (coef == 1) {
            text += factors;
        } else if (coef == -1) {
            text += "-" + factors;
        } else {
            text += to_string(coef) + "*" + factors;
        }
    }
    return text;
}

string format_assignment(const Assignment& values) {
    string text;
    for (const auto& [name, value] : values) {
        if (!text.empty()) {
            text += ", ";
        }
        text += name + "=" + to_string(value);
    }
    return text;
}

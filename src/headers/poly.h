/*  符号维度: 整系数多元多项式.

    一个维度是关于维度变量 (如 B, T, H, D) 的多项式, 每个变量取任意正整数.
    多项式按单项式合并同类项后得到唯一的标准形, 所以 H*D 与 D*H 相等只需比较标准形.
    依据: 两个标准形不同的整系数多项式, 一定能在某组正整数上取到不同的值.
    因此在不含向下取整的范围内, "对任意取值都相等" 是可判定的. */
#pragma once

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>
using namespace std;

/* 单项式: 排好序的变量名列表, 可重复. 空列表是常数项. 例如 B*B*T 是 {B, B, T}. */
using Monomial = vector<string>;

/* 分次字典序: 先比次数, 再比字典序. 它与乘法相容, 多项式长除法要靠这一点终止. */
struct MonomialLess {
    bool operator()(const Monomial& a, const Monomial& b) const;
};

/* unknown 为真表示静态未知的维度 ?, 此时 terms 无意义. 零多项式的 terms 为空. */
struct Poly {
    bool unknown = false;
    map<Monomial, long long, MonomialLess> terms;

    bool operator==(const Poly& other) const;
    bool operator!=(const Poly& other) const;
};

/* 变量到正整数的一组取值. */
using Assignment = map<string, long long>;

/* 相等判断的三种结论: 对任意取值成立 / 存在反例 / 无法判断. */
enum class Verdict { PROVED, REFUTED, UNKNOWN };

Poly make_poly(long long value);
Poly make_symbol(const string& name);
Poly unknown_poly();

/* 是常数时返回它的值, 含变量或未知时返回空. */
optional<long long> constant_of(const Poly& p);

/* 四则运算. 操作数未知或系数溢出 long long 时结果为未知. */
Poly operator+(const Poly& a, const Poly& b);
Poly operator-(const Poly& a, const Poly& b);
Poly operator*(const Poly& a, const Poly& b);

/*  整除. 能写成 a = q * b 时返回 q, 否则返回空. 算法是单除式的多项式长除法. */
optional<Poly> divide_exact(const Poly& a, const Poly& b);

/*  向下取整除法, 用于卷积和池化的输出尺寸.
    能化简就化简, 例如 (2*H + 1) / 2 得 H; 不能化简时引入一个不透明原子 ((H + 1) // 2).
    相同的原子名字相同, 所以结构相等的取整式仍能证明相等. */
Poly divide_floor(const Poly& a, const Poly& b);

/* 把变量同时替换成多项式, 会进入取整原子内部. 表里没有的变量保持不变. */
Poly substitute(const Poly& p, const map<string, Poly>& bindings);

/* 收集出现的变量, 取整原子展开成它内部的变量. */
void collect_symbols(const Poly& p, set<string>& out);

/* 代入一组取值求值. 缺变量、除零或未知时返回空. */
optional<long long> evaluate(const Poly& p, const Assignment& values);

/*  判断 a 与 b 是否对任意正整数取值都相等

    过程:
      · 有一方未知: 无法判断.
      · 标准形相同: 成立.
      · 枚举小取值找反例, 找到就写进 witness 并返回 REFUTED.
      · 没找到反例: 不含取整原子时按上面的定理仍是 REFUTED, 否则无法判断. */
Verdict compare_equal(const Poly& a, const Poly& b, Assignment& witness);

/*  枚举一组小取值, 找到满足 a != b 且两者都不为 1 的取值. 用于广播规则的反例. */
bool find_conflict(const Poly& a, const Poly& b, Assignment& witness);

/*  判断 p >= 0 是否对任意正整数取值成立.
    做法: 令每个变量等于 1 加一个非负数, 展开后系数全非负就成立. 是充分条件. */
Verdict prove_nonneg(const Poly& p, Assignment& witness);

/* 写成 Python 与 ToyTensor 都能读的形式, 如 "B*T + 1"; 未知写成 "?". */
string format_poly(const Poly& p);
string format_assignment(const Assignment& values);

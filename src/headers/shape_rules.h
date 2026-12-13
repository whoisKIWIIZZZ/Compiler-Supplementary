/*  形状分析: 在 SSA 上做抽象解释, 检查每个算子的形状要求.

    算法是前向数据流分析, 迭代到不动点:
      · 格: 整数的抽象值是 多项式 或 ?; 张量的抽象值是每维一个多项式或 ?, 再往上是秩未知.
      · 交汇: phi 把各来源逐维比较, 相同则保留, 不同则变成 ?.
      · 每个值至多上升 "秩 + 2" 次, 所以一定终止.
    分析是模块化的: 每个函数只按自己的签名检查一次, 调用点只看签名.

    每条要求有三种结论:
      · 对任意维度取值都成立: 不输出.
      · 存在反例: 报错, 并给出一组具体取值.
      · 无法判断: 警告, 由生成代码里的运行时检查兜底. */
#pragma once

#include "diagnostics.h"
#include "ir.h"

/*  分析整个模块, 把结果写进每个 Value 的 poly / shape, 诊断写进 diags.
    不能静态证明的调用会把被调函数的 entry_check 置真. */
void check_shapes(Module* m, Diagnostics& diags);
map<string, Poly> call_bindings(const Value* x);

/* 只重新计算一个函数的抽象值, 丢弃诊断. 优化改写之后调用. */
void refresh_shapes(Function* f);

/* 删掉已经证明的 ASSERT. 调用前应先做过形状分析. */
void drop_asserts(Function* f);

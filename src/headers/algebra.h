/*  依赖形状信息的代数化简. 调用前要求抽象值是最新的 (见 refresh_shapes). */
#pragma once

#include "ir.h"

/*  常量折叠与恒等式化简, 返回是否有改动

    标量:
      · 形状分析已经算出常数的整数直接替换, 因此 size(x, 1) 也能折叠.
      · 浮点常量运算就地求值.
    张量, 以下等式都逐位精确成立:
      · x * 1.0, x / 1.0 -> x
      · relu(relu(x)) -> relu(x)
      · transpose(transpose(x, a, b), a, b) -> x
      · reshape(reshape(x, s), t) -> reshape(x, t), 目标与原形状相同时 -> x */
bool simplify_algebra(Function* f);

/*  矩阵链重排, 返回是否有改动

    矩阵乘满足结合律, 不同加括号方式的乘加次数可能相差很大.
    用区间动态规划求最优括号, 代价是符号多项式, 任何一步比较不出大小就放弃重排.
    浮点运算下结果只在舍入误差内相等. */
bool reorder_chains(Function* f);

/* 折叠条件为常数的 if, 并删掉不可达的分支. 不处理循环条件. */
bool fold_branches(Function* f);

/* 一个函数里所有矩阵乘的乘加次数之和, 有形状未知时为 ?. 循环体只计一次. */
Poly matmul_cost(const Function* f);

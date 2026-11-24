/*  第五部分 · 强度削减.

    三件事:
      · 循环里的派生归纳变量: i*k 换成一条只在循环头累加 step*k 的 phi.
      · 乘小常数换成移位与加减 (2 的幂, 2^k±1).
      · 有符号常量除法 / 取余换乘魔数, 用 64 位中间值取乘积高 32 位, 再按符号修正.
    返回是否改动了 IR. */
#pragma once

#include "ir.h"

bool strength_reduce(Function* f);

/*  第五部分 · 常量折叠与代数化简.

    操作数全是常量时直接算出结果; 其余情况按代数恒等式把指令换成操作数或常量.
    替换沿 SSA 的 users 立刻传播, 因此调用一次就能让下游看到新常量; 外层管线会反复调用. */
#pragma once

#include "ir.h"

bool fold_constants(Function* f);

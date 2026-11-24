/*  第五部分 · 循环版本化 (loop unswitching).

    找出循环内条件在循环外已经确定的分支, 复制整个循环:
    一份走 true 分支, 一份走 false 分支, 条件只在预头判断一次.
    条件在复制后的循环里被替换成常量, 后续 pass 可以把其余同样的分支一并折掉.
    为了保持 SSA, 只处理只有一个出口边、且出口目标的全部前驱都在循环内的循环;
    循环内定义、循环外还要用的 i32 值在出口块用 phi 合并. */
#pragma once

#include "ir.h"

bool unswitch_loops(Function* f);

/*  第五部分 · mem2reg.

    把入口块里只被 load / store 访问的标量 alloca 提升成 SSA 值:
    计算支配树与支配边界, 在汇合点插入 phi, 再沿支配树做栈式重命名.
    输出仍是 ir.h 的 Function, 满足 verify_module 的规则. */
#pragma once

#include "ir.h"

/* 对 f 做 mem2reg, 原地修改. 调用前应保证所有块都从入口可达. */
void mem2reg(Function* f);

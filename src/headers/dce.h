/*  第五部分 · 死代码消除.

    从有副作用的指令 (store / call / 终结指令) 出发, 沿 SSA 的 use-def 链标记活值,
    没被标记的纯计算整条删除. phi 的每条入边都算作使用, 保守但不会漏掉活值.
    返回是否真的删了指令. */
#pragma once

#include "ir.h"

bool run_dce(Function* f);

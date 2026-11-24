/*  第五部分 · 控制流简化.

    折叠恒真的条件跳转, 删除不可达块, 合并只有一个前驱的块, 并把退化 phi 换成普通值.
    返回是否改动了 IR. 每个 pass 之后都可以再跑一次直到不动点. */
#pragma once

#include "ir.h"

bool simplify_cfg(Function* f);

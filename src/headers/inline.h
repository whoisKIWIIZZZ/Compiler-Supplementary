/*  第五部分 · 尾递归转循环与函数内联.

    eliminate_tails: 把 return f(...) 形式的自递归调用改成跳回函数入口,
    参数用入口块的 phi 同时更新, 递归由此变成循环.
    inline_calls: 按调用图自底向上迭代, 把小函数、非递归、非逃逸 alloca 的函数体
    克隆到调用点, 用实参替换形参, 多个 return 在 continuation 块用 phi 合并.
    两个 pass 都原地修改 Module, 返回是否改动了 IR. */
#pragma once

#include "ir.h"

bool eliminate_tails(Module* m);
bool inline_calls(Module* m);

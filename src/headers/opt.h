/*  第五部分 · 中间代码优化总入口.

    -opt 时在 IR 生成之后、目标代码生成之前调用一次, 原地修改整个 Module:
      mem2reg -> 尾递归转循环 -> 内联 ->
      (常量折叠 / CFG 简化 / CSE / DCE / LICM / 循环版本化 / 强度削减) 迭代到不动点.
    结束后仍满足 verify_module 的规则. */
#pragma once

#include "ir.h"

void optimize_module(Module* m);

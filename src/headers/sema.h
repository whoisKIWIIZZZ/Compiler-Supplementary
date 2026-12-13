/*  语义分析: 名字、作用域、类型、返回路径、副作用. 不涉及张量形状.

    通过之后保证:
      · 每个 Expression 的 type 已填好, CALL 节点的 builtin 指向选中的重载.
      · 每个函数的 implicit_dims 已填好, 且每个隐式维度都能由某个实参的某一维直接读出.
      · 每个 layer 恰好有一个名为 forward 的函数. */
#pragma once

#include "ast.h"
#include "diagnostics.h"

void check_program_semantics(Unit* unit, Diagnostics& diags);

/*  AST -> IR.

    变量先落到 alloca / load / store, 生成后由 mem2reg 提升成 SSA.
    形状标注翻译成 ASSERT, 由形状分析决定能否静态证明.
    调用前提: 语法与语义分析都没有错误. */
#pragma once

#include "ast.h"
#include "ir.h"

Module* generate_ir(const Unit* unit);

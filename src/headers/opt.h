/*  优化管线: 代数化简、矩阵链重排、分支折叠、CSE、DCE 反复执行到不动点. */
#pragma once

#include <ostream>

#include "ir.h"

/* 优化整个模块. stats 非空时每个函数写一行优化前后的指令数与矩阵乘代价. */
void optimize_module(Module* m, ostream* stats);

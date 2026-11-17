/* 语义分析: 语法通过后检查语义错误. 选做部分, 用 SEMA_ENABLED 控制是否启用. */
#pragma once

#include "diagnostics.h"
#include "ast.h"

/*  检查语义错误, 只应在语法通过后调用.
    unit 是 parse_token_sequence() 返回的树; 每条语义错误记一条报错写进 diagnostics,
    位置按课程规范取:
    重复声明报后一次声明的名字, 未声明报使用处, 给常量赋值报左侧名字.
    参数个数或类型不符、把 void 当值用都报函数名, return 不匹配报 return 关键字.
    循环外的 break 与 continue 报关键字, 常量除零报 '/' 或 '%'.
    int 函数缺返回报函数体的 '}', 缺 main 报文件最后一行.
    预置 int getint() 与 void putint(int). */
void check_program_semantics(CompilationUnit* unit, Diagnostics& diagnostics);
/* 置为 false 时 main.cpp 跳过语义分析 (还没写完时用). */
inline constexpr bool SEMA_ENABLED = true;

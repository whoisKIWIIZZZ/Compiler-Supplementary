//语义分析
#pragma once

#include "diagnostics.h"
#include "ast.h"

// 语法通过后才调用. 每个语义错误调 diags.error(规范规定的位置, 信息):
//   重复声明 -> 后一次声明的名字;  未声明 -> 使用处;  给常量赋值 -> 左侧名字;
//   参数个数/类型不符、void 当值用 -> 函数名;  return 不匹配 -> 'return';
//   循环外 break/continue -> 关键字;  常量除零 -> '/' 或 '%';
//   int 函数缺返回 -> 函数体的 '}' (Block::rbrace_loc);  缺 main -> 文件最后一行 (CompUnit::end_loc).
// 预置 int getint() 与 void putint(int).
void check_semantics(CompUnit* unit, Diagnostics& diags);
// 置为 false 时 main.cpp 跳过语义分析 (还没写完时用).
inline constexpr bool kSemaEnabled = false;


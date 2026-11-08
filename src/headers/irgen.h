// 第三部分 · AST -> LLVM IR.   输入 ast.h 的 CompUnit, 输出 ir.h 的 Module.
//
// 照网页第三部分的算法 2~8 实现 (Impls/irgen.cpp 里已按算法名留好了函数):
//   * 先 declare 外部函数:  declare i32 @getint()   declare void @putint(i32)
//   * 局部变量和形参一律 alloca / load / store, alloca 都放在入口块开头;
//     形参: 参数叫 %n_arg 之类, 进入函数先 alloca 一个 %n 再 store 进去 (网页第十节).
//   * 内层同名变量遮蔽外层: 作用域栈 (网页第三节), 每个变量各有一个 alloca.
//   * 关系运算: icmp 得到 i1, 当值用时再 zext 成 i32; ! 是 icmp eq v, 0 再 zext.
//   * && || 短路: 作条件时用 emitCond 直接跳; 当值用时用 emitBooleanValue 合成 0/1.
//   * 块名提示用网页里的: then / else / end_if / while_cond / while_body / while_exit ...
//   * 当前块已终结 (return / break / continue 之后) 就不再往里加指令.
//   * 函数末尾没有终结指令时: void 函数补 ret void; int 函数补 ret i32 0 (语义保证正确程序走不到这里).
//
// 不依赖语义分析, 调用前 AST 已经过语法检查.
#pragma once

#include "ast.h"
#include "ir.h"

Module* generate_ir(CompUnit* unit);

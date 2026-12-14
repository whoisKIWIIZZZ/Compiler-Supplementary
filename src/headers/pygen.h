/*  IR -> PyTorch 源码.

    SSA 消去 phi 后还原成普通赋值, CFG 按 merge / follow 标记还原成 if 与 while.
    生成的文件依赖 runtime/toytensor_rt.py. */
#pragma once

#include <ostream>

#include "ir.h"

/* 把 ToyTensor 的名字换成不与 Python 冲突的写法. */
string mangle_name(const string& name);

/* dynamic 为真时在每个函数入口都检查形参形状, 用来和静态分析对照. */
void generate_python(const Module* m, bool dynamic, ostream& out);

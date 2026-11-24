/*  第五部分 · 循环不变代码外提.

    给循环补预头, 迭代标记操作数都在循环外或已是不变量的纯计算,
    再按支配先序把它们移到预头, 保证定义仍支配使用.
    除法与取余可能触发除零, 不外提; load / store / call 一律不动. */
#pragma once

#include "ir.h"

bool run_licm(Function* f);

#pragma once
#include "ir.h"

// 在形状分析之后、优化之前检查下标与切片; 可选输出稳定后的值域与检查结论.
void check_ranges(Module* module, Diagnostics& diags, const SourceManager& sources,
                  ostream* report, bool list_values);

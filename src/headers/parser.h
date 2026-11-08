#pragma once

#include <vector>

#include "diagnostics.h"
#include "token.h"
#include "ast.h"
using namespace std;


// 输入: tokenize() 的结果 (以 Eof 结尾).
// 输出: 整棵 AST. 有语法错误时:
//   * 每个错误调 diags.error(意外 Token 的 loc, "Lack of ';'" 之类), 行号取
//     "发现错误时手上那个意外 Token" 的行;
//   * 用 panic-mode 恢复 (同步集合 ; } if while return) 继续分析, 尽量报出全部错误;
//   * 仍返回一棵 (可能不完整的) 树, 文件末尾位置填进 CompUnit::end_loc, 但调用者看到 diags.has_errors() 后不会再用它.
CompUnit* parse(const vector<Token>& tokens, Diagnostics& diags);



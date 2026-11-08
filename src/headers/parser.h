#pragma once

#include <vector>

#include "diagnostics.h"
#include "token.h"
#include "ast.h"
using namespace std;


/*  输入是 tokenize() 的结果, 以 Eof 结尾; 输出是整棵 AST.
    发现语法错误时, 每个错误调 diags.error 报出, 位置取发现错误时手上那个意外 Token 的行.
    报错后用 panic-mode 恢复, 同步集合为 ; } if while return, 尽量把全部错误都报出来.
    即使有错也返回一棵可能不完整的树, 文件末尾位置填进 CompUnit::end_loc.
    调用方看到 diags.has_errors() 后不会再使用这棵树. */
CompUnit* parse(const vector<Token>& tokens, Diagnostics& diags);

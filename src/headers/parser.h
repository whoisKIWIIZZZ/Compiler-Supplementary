/* 语法分析: 把 Token 序列组成 AST. 第二部分. */
#pragma once

#include <vector>

#include "diagnostics.h"
#include "token.h"
#include "ast.h"
using namespace std;


/*  把 Token 序列组装成整棵 AST.
    tokens 是 tokenize_source_text() 的结果, 以 Eof 结尾; 报错写入 diagnostics.
    发现语法错误时, 每个错误记一条报错, 位置取发现错误时手上那个意外 Token 的行.
    记完用 panic-mode 恢复, 同步集合为 ; } if while return, 尽量把全部错误都报出来.
    即使有错也返回一棵可能不完整的树, 文件末尾位置填进 CompilationUnit::end_location;
    调用方看到 diagnostics.has_errors() 后不得再使用这棵树. */
CompilationUnit* parse_token_sequence(const vector<Token>& tokens, Diagnostics& diagnostics);

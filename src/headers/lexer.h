/* 词法分析: 把源码切成 Token 序列. 第一部分, 负责人: 前端 (A). */
#pragma once

#include <string_view>
#include <vector>

#include "diagnostics.h"
#include "token.h"


/*  把整个源文件切成 Token 序列.
    source 是完整源码; 报错写入 diags.
    返回的序列以 TokenKind::Eof 结尾, 它的 loc 指向文件末尾, 方便 parser 向前看.
    空白与注释不产生 Token. 源码里的 CRLF 与 CR 先规范成 LF, 再算行列.
    遇到非法字符或未闭合注释时记一条报错, 然后继续扫描; 未闭合注释报注释的起始位置. */
std::vector<Token> tokenize(std::string_view source, Diagnostics& diags);

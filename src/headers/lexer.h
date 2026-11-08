// 第一部分 · 词法分析.   负责人: 前端 (A)
#pragma once

#include <string_view>
#include <vector>

#include "diagnostics.h"
#include "token.h"



// 把整个源文件切成 Token 序列.
//   * 返回值最后一个元素一定是 TokenKind::Eof (loc 指向文件末尾), 方便 parser 向前看.
//   * 空白与注释不产生 Token.
//   * 非法字符 / 未闭合注释: 调 diags.error(位置, 原因) 后继续扫描, 不产生 Token.
//     未闭合注释报告注释起始位置.
//   * 源码中的 CRLF / CR 先规范成 LF 再算行列.
std::vector<Token> tokenize(std::string_view source, Diagnostics& diags);



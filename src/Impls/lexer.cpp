#include "headers/lexer.h"
#include "headers/todo.h"

/*
 1: pos = 0; line = 1; col = 1;                     // cursor 与位置状态
 2: T = [];                                         // 有序序列，保留重复 Token
 3: while pos < |S| do
 4:     (tok, pos, line, col) = scanToken(S, pos, line, col);             // 扫描一个 Token，见算法 3
 5:     if tok.kind == EOF then break; end if       // 文件结束 / end of file
 6:     if tok.kind != ERROR then T.append(tok); end if
 7: end while
 8: return T;

*/
std::vector<Token> tokenize(std::string_view source, Diagnostics& diags) {
    (void)source;
    (void)diags;
    
    TODO("tokenize (part 1, lexer/lexer.cpp)");
}


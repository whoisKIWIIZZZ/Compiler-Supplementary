/*  接口 ①: 词法分析 -> 语法分析. 负责人: 前端 (A).

    Token 的输出格式由课程规范逐字符比对, 所以 token_spelling 与 format_token 在这里
    一次写死, 其他人不要自己拼字符串. */
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "diagnostics.h"


/* 词法单元的种类. 每个关键字、运算符、界符各占一个取值, 不按类别归并. */
// clang-format off
enum class TokenKind {
    // 标识符 / 常量
    Ident,
    IntConst,
    // 关键字
    KwInt, KwVoid, KwConst, KwIf, KwElse, KwWhile, KwBreak, KwContinue, KwReturn,
    // 运算符
    Plus, Minus, Star, Slash, Percent,          // + - * / %
    Assign,                                     // =
    Eq, Ne, Lt, Gt, Le, Ge,                     // == != < > <= >=
    AndAnd, OrOr, Not,                          // && || !
    // 界符
    LParen, RParen, LBrace, RBrace, Semicolon, Comma,
    // 输入结束. tokenize() 的结果总以一个 Eof 结尾, 但 -token 不输出它.
    Eof,
    // 词法错误 (非法字符), 只在 lexer 内部用, 不会出现在 tokenize() 的结果里.
    Error,
};
// clang-format on

/* 一个词法单元. kind 决定其余字段是否有意义, 见各字段注释. */
struct Token {
    TokenKind kind = TokenKind::Eof;
    std::string lexeme;      // 源文本原样, 如 "main" "<=" "123"
    SourceLoc loc;           // 第一个字符的位置
    std::int64_t value = 0;  // 仅 IntConst 有意义; 是否越界由词法阶段检查
};

/*  取 TokenKind 在 -token 输出"类型"一栏的文字.
    k 是待转换的种类. 关键字、运算符、界符写成带单引号的形式, 如 'int' '<=' '(';
    标识符与整数常量写成 Ident 与 IntConst. */
inline std::string_view token_spelling(TokenKind k) {
    switch (k) {
        case TokenKind::Ident: return "Ident";
        case TokenKind::IntConst: return "IntConst";
        case TokenKind::KwInt: return "'int'";
        case TokenKind::KwVoid: return "'void'";
        case TokenKind::KwConst: return "'const'";
        case TokenKind::KwIf: return "'if'";
        case TokenKind::KwElse: return "'else'";
        case TokenKind::KwWhile: return "'while'";
        case TokenKind::KwBreak: return "'break'";
        case TokenKind::KwContinue: return "'continue'";
        case TokenKind::KwReturn: return "'return'";
        case TokenKind::Plus: return "'+'";
        case TokenKind::Minus: return "'-'";
        case TokenKind::Star: return "'*'";
        case TokenKind::Slash: return "'/'";
        case TokenKind::Percent: return "'%'";
        case TokenKind::Assign: return "'='";
        case TokenKind::Eq: return "'=='";
        case TokenKind::Ne: return "'!='";
        case TokenKind::Lt: return "'<'";
        case TokenKind::Gt: return "'>'";
        case TokenKind::Le: return "'<='";
        case TokenKind::Ge: return "'>='";
        case TokenKind::AndAnd: return "'&&'";
        case TokenKind::OrOr: return "'||'";
        case TokenKind::Not: return "'!'";
        case TokenKind::LParen: return "'('";
        case TokenKind::RParen: return "')'";
        case TokenKind::LBrace: return "'{'";
        case TokenKind::RBrace: return "'}'";
        case TokenKind::Semicolon: return "';'";
        case TokenKind::Comma: return "','";
        case TokenKind::Eof: return "EOF";
        case TokenKind::Error: return "ERROR";
    }
    return "?";
}

/*  拼出 -token 输出里的一行, 不带换行符.
    index 是 Token 的序号, 从 0 开始; t 是要输出的 Token.
    结果形如 <序号>:<类型>:<内容>, 例如 0:'int':"int" 与 1:Ident:"main". */
inline std::string format_token(std::size_t index, const Token& t) {
    std::string line = std::to_string(index);
    line += ':';
    line += token_spelling(t.kind);
    line += ':';
    line += '"';
    line += t.lexeme;
    line += '"';
    return line;
}

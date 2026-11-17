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
enum class TokKind {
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
    // 输入结束. tokenize_source_text() 的结果总以一个 Eof 结尾, 但 -token 不输出它.
    Eof,
    // 词法错误 (非法字符), 只在 lexer 内部用, 不会出现在 tokenize_source_text() 的结果里.
    Error,
};
// clang-format on

/* 一个词法单元. kind 决定其余字段是否有意义, 见各字段注释. */
struct Token {
    TokKind kind = TokKind::Eof;
    std::string lexeme;       // 源文本原样, 如 "main" "<=" "123"
    SourceLocation location;  // 第一个字符的位置
    std::int64_t value = 0;   // 仅 IntConst 有意义; 是否越界由词法阶段检查
};

/* 取 TokKind 在 -token 输出"类型"一栏的文字. */
inline std::string_view token_spelling(TokKind kind) {
    switch (kind) {
        case TokKind::Ident: return "Ident";
        case TokKind::IntConst: return "IntConst";
        case TokKind::KwInt: return "'int'";
        case TokKind::KwVoid: return "'void'";
        case TokKind::KwConst: return "'const'";
        case TokKind::KwIf: return "'if'";
        case TokKind::KwElse: return "'else'";
        case TokKind::KwWhile: return "'while'";
        case TokKind::KwBreak: return "'break'";
        case TokKind::KwContinue: return "'continue'";
        case TokKind::KwReturn: return "'return'";
        case TokKind::Plus: return "'+'";
        case TokKind::Minus: return "'-'";
        case TokKind::Star: return "'*'";
        case TokKind::Slash: return "'/'";
        case TokKind::Percent: return "'%'";
        case TokKind::Assign: return "'='";
        case TokKind::Eq: return "'=='";
        case TokKind::Ne: return "'!='";
        case TokKind::Lt: return "'<'";
        case TokKind::Gt: return "'>'";
        case TokKind::Le: return "'<='";
        case TokKind::Ge: return "'>='";
        case TokKind::AndAnd: return "'&&'";
        case TokKind::OrOr: return "'||'";
        case TokKind::Not: return "'!'";
        case TokKind::LParen: return "'('";
        case TokKind::RParen: return "')'";
        case TokKind::LBrace: return "'{'";
        case TokKind::RBrace: return "'}'";
        case TokKind::Semicolon: return "';'";
        case TokKind::Comma: return "','";
        case TokKind::Eof: return "EOF";
        case TokKind::Error: return "ERROR";
    }
    return "?";
}

/* 拼出 -token 输出里的一行, 不带换行符. 结果形如 <序号>:<类型>:<内容>. */
inline std::string format_token(std::size_t index, const Token& token) {
    std::string line = std::to_string(index);
    line += ':';
    line += token_spelling(token.kind);
    line += ':';
    line += '"';
    line += token.lexeme;
    line += '"';
    return line;
}

/*  接口 ①: 词法分析 -> 语法分析.
    Token 的种类与输出格式都在这里定义, 其他模块不要自己拼 Token 字符串. */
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
    Ident, IntConst, FloatConst, StringConst,
    // 类型关键字
    KwInt, KwFloat, KwVoid, KwTensor, KwIndex, KwDim,
    // 声明关键字
    KwConst, KwLayer, KwParam,
    // 控制流关键字
    KwIf, KwElse, KwWhile, KwBreak, KwContinue, KwReturn,
    // 运算符
    Plus, Minus, Star, Slash, Percent, At,      // + - * / % @
    Assign,                                     // =
    Eq, Ne, Lt, Gt, Le, Ge,                     // == != < > <= >=
    AndAnd, OrOr, Not,                          // && || !
    Question,                                   // ? 未知维度
    // 界符
    LParen, RParen, LBrace, RBrace, LBracket, RBracket, Semicolon, Comma, Scope,
    // 输入结束. tokenize() 的结果总以一个 Eof 结尾, 但 -token 不输出它.
    Eof,
    // 词法错误, 只在 lexer 内部用, 不会出现在 tokenize() 的结果里.
    Error,
};
// clang-format on

/* 一个词法单元. kind 决定其余字段是否有意义, 见各字段注释. */
struct Token {
    TokKind kind = TokKind::Eof;
    std::string lexeme;      // 源文本原样, 如 "main" "<=" "1e-3"; 字符串常量含两端引号
    SourceLoc loc;           // 第一个字符的位置
    std::int64_t value = 0;  // 仅 IntConst 有意义
    double real = 0;         // 仅 FloatConst 有意义
};

/* 取 TokKind 在 -token 输出"类型"一栏的文字. */
std::string_view token_spelling(TokKind k);

/* 拼出 -token 输出里的一行, 不带换行符. 结果形如 <序号>:<类型>:<内容>. */
std::string format_token(std::size_t index, const Token& t);

#include "headers/token.h"
using namespace std;

string_view token_spelling(TokKind k) {
    switch (k) {
        case TokKind::Ident: return "Ident";
        case TokKind::IntConst: return "IntConst";
        case TokKind::FloatConst: return "FloatConst";
        case TokKind::StringConst: return "StringConst";
        case TokKind::KwInt: return "'int'";
        case TokKind::KwFloat: return "'float'";
        case TokKind::KwVoid: return "'void'";
        case TokKind::KwTensor: return "'Tensor'";
        case TokKind::KwIndex: return "'Index'";
        case TokKind::KwDim: return "'dim'";
        case TokKind::KwConst: return "'const'";
        case TokKind::KwLayer: return "'layer'";
        case TokKind::KwParam: return "'param'";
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
        case TokKind::At: return "'@'";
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
        case TokKind::Question: return "'?'";
        case TokKind::LParen: return "'('";
        case TokKind::RParen: return "')'";
        case TokKind::LBrace: return "'{'";
        case TokKind::RBrace: return "'}'";
        case TokKind::LBracket: return "'['";
        case TokKind::RBracket: return "']'";
        case TokKind::Semicolon: return "';'";
        case TokKind::Scope: return "'::'";
        case TokKind::Comma: return "','";
        case TokKind::Eof: return "EOF";
        case TokKind::Error: return "ERROR";
    }
    return "?";
}

string format_token(size_t index, const Token& t) {
    string line = to_string(index);
    line += ':';
    line += token_spelling(t.kind);
    line += ":\"";
    line += t.lexeme;
    line += '"';
    return line;
}

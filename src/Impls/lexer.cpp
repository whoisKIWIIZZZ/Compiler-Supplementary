#include <cctype>

#include "headers/lexer.h"
using namespace std;

inline void advance(string_view s, int& p, int& l, int& c) {
    if (s[p] == '\n') {
        l++;
        c = 1;
    } else c++;
    p++;
}

void skipsth(string_view s, int& p, int& l, int& c, Diagnostics& diags) {
    int n = s.length();
    while (p < n) {
        char ch = s[p];
        if (ch == ' ' || ch == '\t') {
            p++;
            c++;
        } else if (ch == '\n') {
            p++;
            l++;
            c = 1;
        } else if (ch == '/' && p + 1 < n && s[p + 1] == '/') {
            while (p < n && s[p] != '\n') { // 行注释: 一直读到换行符或文件末尾停下
                p++;
                c++;
            }
        } else if (ch == '/' && p + 1 < n && s[p + 1] == '*') {
            SourceLoc st = {l, c};          // 块注释: 先记下起始坐标, 未闭合时报错要用
            p += 2;
            c += 2;          // 跳过开头的两个字符
            while (p < n && !(p + 1 < n && s[p] == '*' && s[p + 1] == '/')) {
                if (s[p] == '\n') {
                    l++;
                    c = 1;
                } else c++;
                p++;
            }
            if (p >= n) {
                diags.error(st, "unterminated comment");
                return;
            }
            p += 2;
            c += 2;          // 跳过结尾的两个字符
        } else {
            return;
        }
    }
}

string scanIdentifier(string_view s, int& p, int& c) {
    int st = p;
    while (p < (int)s.length() && (std::isalpha(static_cast<unsigned char>(s[p])) || s[p] == '_' ||
                                   std::isdigit(static_cast<unsigned char>(s[p])))) {
        p++;
        c++;
    }
    return string(s.substr(st, p - st));
}

string scanNum(string_view s, int& p, int& c) {
    int st = p;
    while (p < (int)s.length() && std::isdigit(static_cast<unsigned char>(s[p]))) {
        p++;
        c++;
    }
    return string(s.substr(st, p - st));
}

long long value(const string& x) {
    long long v = 0;
    for (char ch : x) {
        v = v * 10 + (ch - '0');
        if (v > 2147483648LL) return v;
    }
    return v;
}

TokenKind keyword(const string& x) {
    if (x == "int") return TokenKind::KwInt;
    if (x == "void") return TokenKind::KwVoid;
    if (x == "const") return TokenKind::KwConst;
    if (x == "if") return TokenKind::KwIf;
    if (x == "else") return TokenKind::KwElse;
    if (x == "while") return TokenKind::KwWhile;
    if (x == "break") return TokenKind::KwBreak;
    if (x == "continue") return TokenKind::KwContinue;
    if (x == "return") return TokenKind::KwReturn;
    return TokenKind::Ident;
}

int dfa_step(int st, char ch) {
    if (st == 0) {
        switch (ch) {
            case '+': return 1;
            case '-': return 2;
            case '*': return 3;
            case '/': return 4;
            case '%': return 5;
            case '=': return 6;
            case '!': return 8;
            case '<': return 10;
            case '>': return 12;
            case '&': return 14;
            case '|': return 16;
            case '(': return 18;
            case ')': return 19;
            case '{': return 20;
            case '}': return 21;
            case ';': return 22;
            case ',': return 23;
        }
        return -1;
    }
    if (st == 6 && ch == '=') return 7;
    if (st == 8 && ch == '=') return 9;
    if (st == 10 && ch == '=') return 11;
    if (st == 12 && ch == '=') return 13;
    if (st == 14 && ch == '&') return 15;
    if (st == 16 && ch == '|') return 17;
    return -1;
}

/*  p 处一个完整字符的字节数. 首字节是合法的 UTF-8 前缀且后续字节齐全时返回序列长度,
    否则返回 1, 让错误恢复只消费一个字节. */
int char_length(string_view s, int p) {
    unsigned char lead = static_cast<unsigned char>(s[p]);
    int len = 0;
    if (lead < 0x80) return 1;
    if ((lead & 0xE0) == 0xC0) len = 2;
    else if ((lead & 0xF0) == 0xE0) len = 3;
    else if ((lead & 0xF8) == 0xF0) len = 4;
    else return 1;
    if (p + len > (int)s.length()) return 1;
    for (int i = 1; i < len; ++i) {
        if ((static_cast<unsigned char>(s[p + i]) & 0xC0) != 0x80) return 1;
    }
    return len;
}

/*  非法字符在报错里的写法: 反斜杠写两次, 单引号改用双引号括起, 其余原样夹一对单引号. */
string quoted_char(const string& ch) {
    if (ch == "'") return "\"'\"";
    if (ch == "\\") return "'\\\\'";
    return "'" + ch + "'";
}

scan_res scanToken(string_view source, int p, int l, int c, Diagnostics& diags) {
    // 跳过空白与注释; 若已到末尾, 下面的 p >= n 分支会返回 Eof.
    skipsth(source, p, l, c, diags);
    int n = source.length();
    int start = p;
    SourceLoc sl = {l, c};
    Token tok;
    tok.loc = sl;
    if (p >= n) {
        tok.kind = TokenKind::Eof;
        return {tok, p, l, c};
    }

    // 标识符: 首字符是字母或下划线, 后面可以跟数字.
    char ch = source[p];
    if (std::isalpha(static_cast<unsigned char>(ch)) || ch == '_') {
        tok.lexeme = scanIdentifier(source, p, c);
        tok.kind = keyword(tok.lexeme);
        return {tok, p, l, c};
    }

    if (std::isdigit(static_cast<unsigned char>(ch))) {
        tok.lexeme = scanNum(source, p, c);
        tok.kind = TokenKind::IntConst;
        tok.value = value(tok.lexeme);
        if (tok.value > 2147483648LL) diags.error(sl, "integer out of range: " + tok.lexeme);
        return {tok, p, l, c};
    }

    // 运算符与界符: 跑 DFA, 记住最后一次接受的状态, 供最长匹配回退.
    int st = 0;
    bool acc = false;
    int ast = 0, ap = 0, al = 0, ac = 0;
    while (p < n && dfa_step(st, source[p]) != -1) {
        st = dfa_step(st, source[p]);
        advance(source, p, l, c);
        if (dfa_kind[st] != TokenKind::Error) {
            acc = true;
            ast = st;
            ap = p;
            al = l;
            ac = c;
        }
    }
    if (acc) {
        p = ap;
        l = al;
        c = ac;  // 回退到最后接受的位置
        tok.kind = dfa_kind[ast];
        tok.lexeme = string(source.substr(start, p - start));
        return {tok, p, l, c};
    }
    // 非法字符: 报错后整字符消费掉, 否则外层会卡在原地反复报同一个字符.
    int len = char_length(source, start);
    diags.error(sl, "illegal character " + quoted_char(string(source.substr(start, len))));
    p = start;
    l = sl.line;
    c = sl.column;
    for (int i = 0; i < len; ++i) {
        advance(source, p, l, c);
    }
    tok.kind = TokenKind::Error;
    return {tok, p, l, c};
}

bool valid(TokenKind k) {
    return k != TokenKind::Error;
}

vector<Token> tokenize(string_view source, Diagnostics& diags) {
    // CRLF / CR 先统一成 LF
    string src;
    int s = source.length();
    for (int i = 0; i < s; i++) {
        if (source[i] == '\r') {
            src += '\n';
            if (i + 1 < s && source[i + 1] == '\n') i++;
        } else src += source[i];
    }
    source = src;

    // 反复调 scanToken 直到扫出 Eof.
    int pos = 0, line = 1, col = 1;
    vector<Token> t = {};
    s = source.length();
    while (pos < s) {
        Token tok;
        auto [to, p, l, c] = scanToken(source, pos, line, col, diags);
        tok = to;
        pos = p;
        line = l;
        col = c;
        if (tok.kind == TokenKind::Eof) break;
        if (valid(tok.kind)) {
            t.push_back(tok);
        }
    }

    // 循环遇到 Eof 就跳出, 补一个 Eof 收尾, 让 parser 不需要判越界.
    Token eof;
    eof.kind = TokenKind::Eof;
    eof.loc = {t.back().loc.line + 1, col};
    t.push_back(eof);
    return t;
}

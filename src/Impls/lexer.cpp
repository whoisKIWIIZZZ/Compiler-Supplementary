#include <cctype>
#include <cstdlib>
#include <unordered_map>

#include "headers/lexer.h"
using namespace std;

inline void advance(string_view s, int& p, int& l, int& c) {
    if (s[p] == '\n') {
        l++;
        c = 1;
    } else {
        c++;
    }
    p++;
}

void skipsth(string_view s, int& p, int& l, int& c, Diagnostics& diags, size_t file) {
    const int n = s.length();
    while (p < n) {
        const char ch = s[p];
        if (ch == ' ' || ch == '\t') {
            p++;
            c++;
        } else if (ch == '\n') {
            p++;
            l++;
            c = 1;
        } else if (ch == '/' && p + 1 < n && s[p + 1] == '/') {
            // 行注释: 一直读到换行符或文件末尾停下
            while (p < n && s[p] != '\n') {
                p++;
                c++;
            }
        } else if (ch == '/' && p + 1 < n && s[p + 1] == '*') {
            // 块注释: 先记下起始坐标, 未闭合时报错要用
            const SourceLoc st = {l, c, file};
            p += 2;
            c += 2;  // /*
            while (p < n && !(p + 1 < n && s[p] == '*' && s[p + 1] == '/')) {
                if (s[p] == '\n') {
                    l++;
                    c = 1;
                } else {
                    c++;
                }
                p++;
            }
            if (p >= n) {
                diags.report_error(st, "块注释没有结束");
                return;
            }
            p += 2;
            c += 2;  // */
        } else {
            return;
        }
    }
}

string scanid(string_view s, int& p, int& c) {
    const int st = p;
    while (p < (int)s.length() &&
           (isalpha((unsigned char)(s[p])) || s[p] == '_' || isdigit((unsigned char)(s[p])))) {
        p++;
        c++;
    }
    return string(s.substr(st, p - st));
}

// return string instead of ll
string scanint(string_view s, int& p, int& c) {
    const int st = p;
    while (p < (int)s.length() && isdigit((unsigned char)(s[p]))) {
        p++;
        c++;
    }
    return string(s.substr(st, p - st));
}

//string -> ll
long long parseint(const string& x) {
    long long v = 0;
    for (char ch : x) {
        v = v * 10 + (ch - '0');
        if (v > 2147483648LL) {
            return v;
        }
    }
    return v;
}

TokKind parseid(const string& x) {
    static const unordered_map<string, TokKind> keywords = {
        {"int", TokKind::KwInt},       {"float", TokKind::KwFloat},
        {"void", TokKind::KwVoid},     {"Tensor", TokKind::KwTensor},
        {"Index", TokKind::KwIndex},   {"dim", TokKind::KwDim},
        {"const", TokKind::KwConst},   {"layer", TokKind::KwLayer},
        {"param", TokKind::KwParam},   {"if", TokKind::KwIf},
        {"else", TokKind::KwElse},     {"while", TokKind::KwWhile},
        {"break", TokKind::KwBreak},   {"continue", TokKind::KwContinue},
        {"return", TokKind::KwReturn},
    };

    auto found = keywords.find(x);
    if (found == keywords.end()) {
        return TokKind::Ident;
    }
    return found->second;
}

bool scan_fraction(string_view s, int& p, int& c) {
    const int n = s.length();
    int q = p;
    bool accepted = false;

    // 小数部分: 点后面至少一位数字才接受.
    if (q + 1 < n && s[q] == '.' && isdigit((unsigned char)(s[q + 1]))) {
        ++q;
        while (q < n && isdigit((unsigned char)(s[q]))) {
            ++q;
        }
        accepted = true;
        c += q - p;
        p = q;
    }

    // 指数部分: 读到数字才接受, 否则停在上一个接受位置, 即最长匹配的回退.
    if (q < n && (s[q] == 'e' || s[q] == 'E')) {
        ++q;
        if (q < n && (s[q] == '+' || s[q] == '-')) {
            ++q;
        }
        if (q < n && isdigit((unsigned char)(s[q]))) {
            while (q < n && isdigit((unsigned char)(s[q]))) {
                ++q;
            }
            accepted = true;
            c += q - p;
            p = q;
        }
    }
    return accepted;
}

int step_dfa_transition(int st, char ch) {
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
            case '@': return 24;
            case '[': return 25;
            case ']': return 26;
            case '?': return 27;
        }
        return -1;
    }
    if (st == 6 && ch == '=') {
        return 7;
    }
    if (st == 8 && ch == '=') {
        return 9;
    }
    if (st == 10 && ch == '=') {
        return 11;
    }
    if (st == 12 && ch == '=') {
        return 13;
    }
    if (st == 14 && ch == '&') {
        return 15;
    }
    if (st == 16 && ch == '|') {
        return 17;
    }
    return -1;
}

/*  p 处一个完整字符的字节数. 首字节是合法的 UTF-8 前缀且后续字节齐全时返回序列长度,
    否则返回 1, 让错误恢复只消费一个字节. */
int char_length(string_view s, int p) {
    const unsigned char lead = (unsigned)(s[p]);
    int len = 0;
    if (lead < 0x80) {
        return 1;
    }
    if ((lead & 0xE0) == 0xC0) {
        len = 2;
    } else if ((lead & 0xF0) == 0xE0) {
        len = 3;
    } else if ((lead & 0xF8) == 0xF0) {
        len = 4;
    } else {
        return 1;
    }
    if (p + len > (int)s.length()) {
        return 1;
    }
    for (int i = 1; i < len; ++i) {
        if (((unsigned)(s[p + i]) & 0xC0) != 0x80) { //0x80–0xBF非法
            return 1;
        }
    }
    return len;
}

/*  非法字符在报错里的写法: 反斜杠写两次, 单引号改用双引号括起, 其余原样夹一对单引号. */
string format(const string& ch) {
    if (ch == "'") {
        return "\"'\"";
    }
    if (ch == "\\") {
        return "'\\\\'";
    }
    return "'" + ch + "'";
}

ScanResult scan_next_token(string_view source, int p, int l, int c, Diagnostics& diags, size_t file) {
    // 跳过空白与注释; 若已到末尾, 下面的 p >= n 分支会返回 Eof.
    skipsth(source, p, l, c, diags, file);
    const int n = source.length();
    const int start = p;
    const SourceLoc sl = {l, c, file};
    Token tok;
    tok.loc = sl;

    if (p >= n) {
        tok.kind = TokKind::Eof;
        return {tok, p, l, c};
    }

    // 标识符: 首字符是字母或下划线, 后面可以跟数字.
    const char ch = source[p];
    if (isalpha((unsigned char)(ch)) || ch == '_') {
        tok.lexeme = scanid(source, p, c);
        tok.kind = parseid(tok.lexeme);
        return {tok, p, l, c};
    }

    // 数值: 先取整数部分, 能继续匹配小数或指数时才是浮点常量.
    if (isdigit((unsigned char)(ch))) {
        tok.lexeme = scanint(source, p, c);
        if (scan_fraction(source, p, c)) {
            tok.lexeme = string(source.substr(start, p - start));
            tok.kind = TokKind::FloatConst;
            tok.real = strtod(tok.lexeme.c_str(), nullptr);
            return {tok, p, l, c};
        }

        tok.kind = TokKind::IntConst;
        tok.value = parseint(tok.lexeme);
        if (tok.value > 2147483647LL) {
            diags.report_error(sl, "整数常量超出 int 范围: " + tok.lexeme);
        }
        return {tok, p, l, c};
    }

    // 字符串: 不支持转义, 不允许跨行.
    if (ch == '"') {
        ++p;
        while (p < n && source[p] != '"' && source[p] != '\n') {
            ++p;
        }
        if (p >= n || source[p] == '\n') {
            diags.report_error(sl, "字符串缺少右引号");
            tok.kind = TokKind::Error;
            return {tok, p, l, c + (p - start)};
        }
        ++p;
        tok.lexeme = string(source.substr(start, p - start));
        tok.kind = TokKind::StringConst;
        return {tok, p, l, c + (p - start)};
    }

    if (source.substr(p, 2) == "::") {
        tok.kind = TokKind::Scope;
        tok.lexeme = "::";
        return {tok, p + 2, l, c + 2};
    }
    // 运算符与界符: 跑 DFA, 记住最后一次接受的状态, 供最长匹配回退.
    // 只有这里需要 advance.
    int st = 0;
    bool acc = false;
    int ast = 0;
    int ap = 0;
    int al = 0;
    int ac = 0;
    while (p < n) {
        const int next_state = step_dfa_transition(st, source[p]);
        if (next_state == -1) {
            break;
        }
        st = next_state;
        advance(source, p, l, c);
        if (dfa_accepting_kinds[st] != TokKind::Error) {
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
        tok.kind = dfa_accepting_kinds[ast];
        tok.lexeme = string(source.substr(start, p - start));
        return {tok, p, l, c};
    }

    // 非法字符: 报错后整字符消费掉, 否则外层会卡在原地反复报同一个字符.
    const int len = char_length(source, start);
    diags.report_error(sl, "非法字符 " + format(string(source.substr(start, len))));
    p = start;
    l = sl.line;
    c = sl.column;
    for (int i = 0; i < len; ++i) {
        advance(source, p, l, c);
    }
    tok.kind = TokKind::Error;
    return {tok, p, l, c};
}

bool is_valid_token(TokKind k) {
    return k != TokKind::Error;
}

vector<Token> tokenize(string_view source, Diagnostics& diags, size_t file) {
    // CRLF / CR 先统一成 LF
    string src;
    int s = source.length();
    for (int i = 0; i < s; i++) {
        if (source[i] == '\r') {
            src += '\n';
            if (i + 1 < s && source[i + 1] == '\n') {
                i++;
            }
        } else {
            src += source[i];
        }
    }
    source = src;

    // 反复调 scan_next_token 直到扫出 Eof.
    int pos = 0;
    int line = 1;
    int col = 1;
    vector<Token> t = {};
    s = source.length();
    while (pos < s) {
        const ScanResult result = scan_next_token(source, pos, line, col, diags, file);
        const Token& tok = result.tok;
        pos = result.pos;
        line = result.line;
        col = result.col;
        if (tok.kind == TokKind::Eof) {
            break;
        }
        if (is_valid_token(tok.kind)) {
            t.push_back(tok);
        }
    }

    // 循环遇到 Eof 就跳出, 补一个 Eof 收尾, 让 parser 不需要判越界.
    Token eof;
    eof.kind = TokKind::Eof;
    eof.loc = {line, col, file};
    t.push_back(eof);
    return t;
}

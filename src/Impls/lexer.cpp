#include <cctype>

#include "headers/lexer.h"
using namespace std;

/*  scanToken 的返回值: 扫出的 Token 与扫描结束后的位置.
    pos、line、col 是下一个 Token 的起点, 调用方写回后继续扫描. */
struct scan_res {
    Token tok;
    int pos, line, col;
};

/*  前进一个字符, 顺带维护行列号.
    s[p] 是换行时行号加 1、列号归 1, 否则列号加 1. 调用方保证 p 落在 s 范围内. */
inline void advance(string_view s, int& p, int& l, int& c) {
    if (s[p] == '\n') {
        l++;
        c = 1;
    } else c++;
    p++;
}

/*  跳过空白与注释

    输入:
      · s: 整个源文本.
      · p, l, c: 当前位置与它的行列号; 三个都是引用, 函数就地改写.
      · diags: 报错容器.
    过程: 反复看 s[p], 直到遇到既不是空白也不是注释开头的字符.
      · 空格与制表符: p 与 c 各加 1.
      · 换行: p 加 1, 行号加 1, 列号归 1.
      · 行注释: 吃掉两个斜杠之后到行尾之前的所有字符, 不消费那个换行.
      · 块注释: 吃掉开头标记与结尾标记之间的全部内容, 途中的换行照常累计行号.
        · 若扫到文件末尾还没见到结尾标记, 记一条 unterminated comment 并返回, 位置取注释起点.
      · 其他字符: 返回, 它就是下一个 Token 的首字符.
    输出: 无返回值. 出口时 p, l, c 指向下一个 Token 的首字符, 或文件末尾. */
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

/*  扫一个标识符或关键字, 从 p 起吃掉 [A-Za-z0-9_] 的最长前缀.
    p 与 c 就地前进, 返回吃到的源文本; 首字符是字母或下划线由调用方保证. */
string scanIdentifier(string_view s, int& p, int& c) {
    int st = p;
    while (p < (int)s.length() && (std::isalpha(static_cast<unsigned char>(s[p])) || s[p] == '_' ||
                                   std::isdigit(static_cast<unsigned char>(s[p])))) {
        p++;
        c++;
    }
    return string(s.substr(st, p - st));
}

/*  扫一串十进制数字, 从 p 起吃掉 [0-9] 的最长前缀.
    p 与 c 就地前进, 返回吃到的源文本; 首字符是数字由调用方保证. */
string scanNum(string_view s, int& p, int& c) {
    int st = p;
    while (p < (int)s.length() && std::isdigit(static_cast<unsigned char>(s[p]))) {
        p++;
        c++;
    }
    return string(s.substr(st, p - st));
}

/*  把一串十进制数字转成数值.
    累加过程一旦超过 2147483648 就立即返回, 不再往下算, 防止 long long 溢出.
    上界取 2147483648 而不是 2147483647, 让 -2147483648 也能原样返回, 越界由调用方判断. */
long long value(const string& x) {
    long long v = 0;
    for (char ch : x) {
        v = v * 10 + (ch - '0');
        if (v > 2147483648LL) return v;
    }
    return v;
}

/*  查关键字表, 返回对应的关键字种类.
    x 是已经扫出的标识符文本; 不是关键字时返回 TokenKind::Ident. */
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

/*  运算符和界符的 DFA. 状态 0 是起点, -1 是死状态.
    dfa_kind[状态] 是这个状态接受的 Token, Error 表示不是接受状态.
      0 起点
      1 +   2 -   3 *   4 /   5 %
      6 =   7 ==  8 !   9 !=
     10 <  11 <= 12 >  13 >=
     14 &(不接受)  15 &&  16 |(不接受)  17 ||
     18 (  19 )  20 {  21 }  22 ;  23 , */
const TokenKind dfa_kind[24] = {
    TokenKind::Error,  TokenKind::Plus,    TokenKind::Minus,     TokenKind::Star,
    TokenKind::Slash,  TokenKind::Percent, TokenKind::Assign,    TokenKind::Eq,
    TokenKind::Not,    TokenKind::Ne,      TokenKind::Lt,        TokenKind::Le,
    TokenKind::Gt,     TokenKind::Ge,      TokenKind::Error,     TokenKind::AndAnd,
    TokenKind::Error,  TokenKind::OrOr,    TokenKind::LParen,    TokenKind::RParen,
    TokenKind::LBrace, TokenKind::RBrace,  TokenKind::Semicolon, TokenKind::Comma,
};

/*  DFA 的一步转移, 状态编号与接受状态见上面的 dfa_kind.
    没有对应转移时返回 -1, 调用方据此结束推进. */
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

/*  扫描单个 Token (Longest-Match)

    输入:
      · source: 整个源文本.
      · p, l, c: 本次扫描的起点, 分别是从 0 开始的字符下标与从 1 开始的行列号.
      · diags: 报错容器.
    过程:
      · 调 skipsth 跳过空白与注释, 把 p, l, c 推进到 Token 的首字符.
      · 若 p 已到 source 末尾, 输出 Eof 并结束.
      · 若首字符属于 [A-Za-z_], 取最长前缀 [A-Za-z0-9_]*, 再查关键字表定种类.
      · 若首字符属于 [0-9], 取最长前缀 [0-9]*, 转成数值.
        超过 2147483648 时报 integer out of range, 位置取 Token 起点.
      · 否则跑运算符与界符的 DFA:
          · 每步调 dfa_step 推进, 到达接受状态时记下当时的状态与 p, l, c.
          · 推不动时回退到最后一次接受的位置, 种类取该状态在 dfa_kind 里的值.
      · 若 DFA 从未到达接受状态, 报 unexpected character, 再吃掉一个字符保证前进.
    输出:
      · tok: 扫出的 Token. 种类为 Eof、标识符、关键字、整数常量、运算符、界符之一;
        非法字符时种类为 Error, 同时往 diags 写一条报错, 由调用方过滤.
      · pos, line, col: 下一个 Token 的起点, 调用方写回后继续扫描. */
scan_res scanToken(string_view source, int p, int l, int c, Diagnostics& diags) {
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
    // 运算符与界符跑 DFA, 记住最后一次接受的状态, 供最长匹配回退.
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
    // 非法字符: 报错后消费掉一个字符, 保证外层循环不会原地打转.
    diags.error(sl, string("unexpected character ") + source[start]);
    p = start;
    l = sl.line;
    c = sl.column;
    advance(source, p, l, c);
    tok.kind = TokenKind::Error;
    return {tok, p, l, c};
}

/*  Error 是词法报错的占位, 不是真正的 Token, 不进 tokenize() 的结果. */
bool valid(TokenKind k) {
    return k != TokenKind::Error;
}

/*  把源文本切成 Token 序列

    输入:
      · source: 整个源文本, 换行可能是 CRLF 或 CR.
      · diags: 报错容器.
    过程:
      · 规范换行: 把 CR 与 CRLF 都换成 LF, 之后行列号只需要按换行符累加.
      · 从 p = 0, l = 1, c = 1 开始, 反复调 scanToken 直到扫出 Eof.
        · 每轮把 scanToken 返回的 pos, line, col 写回, 作为下一轮的起点.
        · 只有种类合法的 Token 才追加进结果, Error 只留下报错.
      · 补一个 Eof 收尾, 让 parser 不必判断是否越界.
    输出: Token 序列, 最后一个元素是 Eof. 词法错误不产生 Token, 只记报错. */
vector<Token> tokenize(string_view source, Diagnostics& diags) {
    //CRLF / CR 先统一成 LF
    //我不理解opus为什么非要我这么干,但先这样吧
    string src;
    int s = source.length();
    for (int i = 0; i < s; i++) {
        if (source[i] == '\r') {
            src += '\n';
            if (i + 1 < s && source[i + 1] == '\n') i++;
        } else src += source[i];
    }
    source = src;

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
    // 循环遇到 Eof 就跳出, 这里补一个 Eof 收尾, 让 parser 不需要判越界.
    Token eof;
    eof.kind = TokenKind::Eof;
    eof.loc = {t.back().loc.line + 1, col};
    t.push_back(eof);
    return t;
}

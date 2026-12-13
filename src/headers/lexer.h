/*  词法分析: 把源码切成 Token 序列. 由 ToyC 词法分析器扩展而来.

    对外只需要 tokenize. 其余函数是把扫一个 Token 的过程逐层拆开,
    便于每一步单独读. Token 的种类与输出格式见 token.h; 报错统一写进 Diagnostics. */
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "diagnostics.h"
#include "token.h"
using namespace std;

/*  scan_next_token 的返回值: 扫出的 Token 与扫描结束后的位置.
    pos、line、col 是下一个 Token 的起点, 调用方写回后继续扫描. */
struct ScanResult {
    Token tok;
    int pos, line, col;
};

/*  前进一个字符, 顺带维护行列号.
    s[p] 是换行时行号加 1、列号归 1, 否则列号加 1.
    调用方保证 p 落在 s 范围内. */
inline void advance(string_view s, int& p, int& l, int& c);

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
        · 若扫到文件末尾还没见到结尾标记, 记一条错误并返回,
          位置取注释起点.
      · 其他字符: 返回, 它就是下一个 Token 的首字符.
    输出: 无返回值. 出口时 p, l, c 指向下一个 Token 的首字符, 或文件末尾. */
void skipsth(string_view s, int& p, int& l, int& c, Diagnostics& diags, size_t file = 0);

/*  扫一个标识符或关键字, 从 p 起吃掉 [A-Za-z0-9_] 的最长前缀.
    p 与 c 就地前进, 返回吃到的源文本; 首字符是字母或下划线由调用方保证. */
string scanid(string_view s, int& p, int& c);

/*  扫一串十进制数字, 从 p 起吃掉 [0-9] 的最长前缀.
    p 与 c 就地前进, 返回吃到的源文本; 首字符是数字由调用方保证. */
string scanint(string_view s, int& p, int& c);

/*  在整数部分之后继续匹配浮点数的尾部

    识别 (.[0-9]+)?([eE][+-]?[0-9]+)? 的最长非空前缀.
    匹配成功时 p 与 c 前进到尾部之后并返回 true; 一个字符都匹配不上时不移动, 返回 false.
    例如 1e 只接受 1, 剩下的 e 留给下一个 Token. */
bool scan_fraction(string_view s, int& p, int& c);

/*  把一串十进制数字转成数值.
    累加过程一旦超过 2147483648 就立即返回, 不再往下算, 防止 long long 溢出.
    上界取 2147483648 而不是 2147483647, 让 -2147483648 也能原样返回,
    越界由调用方判断. */
long long parseint(const string& x);

/*  查关键字表, 返回对应的关键字种类.
    x 是已经扫出的标识符文本; 不是关键字时返回 TokKind::Ident. */
TokKind parseid(const string& x);

/*  运算符和界符的 DFA. 状态 0 是起点, -1 是死状态.
    dfa_accepting_kinds[状态] 是这个状态接受的 Token, Error 表示不是接受状态.
      0 起点
      1 +   2 -   3 *   4 /   5 %
      6 =   7 ==  8 !   9 !=
     10 <  11 <= 12 >  13 >=
     14 &(不接受)  15 &&  16 |(不接受)  17 ||
     18 (  19 )  20 {  21 }  22 ;  23 ,
     24 @  25 [  26 ]  27 ? */
inline constexpr TokKind dfa_accepting_kinds[28] = {
    TokKind::Error,    TokKind::Plus,     TokKind::Minus,     TokKind::Star,   TokKind::Slash,
    TokKind::Percent,  TokKind::Assign,   TokKind::Eq,        TokKind::Not,    TokKind::Ne,
    TokKind::Lt,       TokKind::Le,       TokKind::Gt,        TokKind::Ge,     TokKind::Error,
    TokKind::AndAnd,   TokKind::Error,    TokKind::OrOr,      TokKind::LParen, TokKind::RParen,
    TokKind::LBrace,   TokKind::RBrace,   TokKind::Semicolon, TokKind::Comma,  TokKind::At,
    TokKind::LBracket, TokKind::RBracket, TokKind::Question,
};

/*  DFA 的一步转移, 状态编号与接受状态见上面的 dfa_accepting_kinds.
    没有对应转移时返回 -1, 调用方据此结束推进. */
int step_dfa_transition(int st, char ch);

/*  扫描单个 Token (Longest-Match)

    输入:
      · s: 整个源文本.
      · p, l, c: 本次扫描的起点, 分别是从 0 开始的字符下标与从 1 开始的行列号.
      · diags: 报错容器.
    过程:
      · 调 skipsth 跳过空白与注释, 把 p, l, c 推进到 Token 的首字符.
      · 若 p 已到 s 末尾, 输出 Eof 并结束.
      · 若首字符属于 [A-Za-z_], 取最长前缀 [A-Za-z0-9_]*, 再查关键字表定种类.
      · 若首字符属于 [0-9], 取最长前缀 [0-9]*, 再试着匹配小数与指数部分.
        匹配上就是浮点常量, 否则是整数常量, 超过 2147483647 时报错.
      · 若首字符是双引号, 读到同一行的下一个双引号为止, 得到字符串常量.
      · 否则跑运算符与界符的 DFA:
          · 每步调 step_dfa_transition 推进, 到达接受状态时记下当时的状态与位置.
          · 推不动时回退到最后一次接受的位置, 种类取该状态在 dfa_accepting_kinds 里的值.
      · 若 DFA 从未到达接受状态, 报非法字符, 再吃掉一个字符保证前进.
    输出:
      · tok: 扫出的 Token. 种类为 Eof、标识符、关键字、常量、运算符、界符之一;
        非法字符时种类为 Error, 同时往 diags 写一条报错, 由调用方过滤.
      · p, l, c: 下一个 Token 的起点, 调用方写回后继续扫描. */
ScanResult scan_next_token(string_view source, int p, int l, int c, Diagnostics& diags, size_t file = 0);

/*  Error 是词法报错的占位, 不是真正的 Token, 不进 tokenize() 的结果. */
bool is_valid_token(TokKind k);

/*  把源文本切成 Token 序列

    输入:
      · s: 整个源文本, 换行可能是 CRLF 或 CR.
      · diags: 报错容器.
    过程:
      · 规范换行: 把 CR 与 CRLF 都换成 LF, 之后行列号只需要按换行符累加.
      · 从 p = 0, l = 1, c = 1 开始, 反复调 scan_next_token 直到扫出 Eof.
        · 每轮把 scan_next_token 返回的 p, l, c 写回, 作为下一轮的起点.
        · 只有种类合法的 Token 才追加进结果, Error 只留下报错.
      · 补一个 Eof 收尾, 让 parser 不必判断是否越界.
    输出: Token 序列, 最后一个元素是 Eof. 词法错误不产生 Token, 只记报错. */
vector<Token> tokenize(string_view source, Diagnostics& diags, size_t file = 0);

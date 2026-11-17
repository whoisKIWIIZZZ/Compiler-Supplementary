#include <cctype>

#include "headers/lexer.h"
using namespace std;

inline void advance(string_view source, int& pos, int& line, int& col) {
    if (source[pos] == '\n') {
        line++;
        col = 1;
    } else {
        col++;
    }
    pos++;
}

void skipsth(string_view source, int& pos, int& line, int& col,
                                  Diagnostics& diagnostics) {
    const int length = source.length();
    while (pos < length) {
        const char character = source[pos];
        if (character == ' ' || character == '\t') {
            pos++;
            col++;
        } else if (character == '\n') {
            pos++;
            line++;
            col = 1;
        } else if (character == '/' && pos + 1 < length &&
                   source[pos + 1] == '/') {
            // 行注释: 一直读到换行符或文件末尾停下
            while (pos < length && source[pos] != '\n') {
                pos++;
                col++;
            }
        } else if (character == '/' && pos + 1 < length &&
                   source[pos + 1] == '*') {
            // 块注释: 先记下起始坐标, 未闭合时报错要用
            const SourceLocation comment_start = {line, col};
            pos += 2;
            col += 2;  // "/*"
            while (pos < length &&
                   !(pos + 1 < length && source[pos] == '*' &&
                     source[pos + 1] == '/')) {
                if (source[pos] == '\n') {
                    line++;
                    col = 1;
                } else {
                    col++;
                }
                pos++;
            }
            if (pos >= length) {
                diagnostics.report_error(comment_start, "unterminated comment");
                return;
            }
            pos += 2;
            col += 2;  // "*/"
        } else {
            return;
        }
    }
}

string scanid(string_view source, int& pos, int& col) {
    const int start = pos;
    while (pos < (int)source.length() &&
           (std::isalpha((unsigned)(source[pos])) || source[pos] == '_' ||
            std::isdigit((unsigned)(source[pos])))) {
        pos++;
        col++;
    }
    return string(source.substr(start, pos - start));
}

string scanint(string_view source, int& pos, int& col) {
    const int start = pos;
    while (pos < (int)source.length() && std::isdigit((unsigned)(source[pos]))) {
        pos++;
        col++;
    }
    return string(source.substr(start, pos - start));
}

long long parseint(const string& digit_text) {
    long long v = 0;
    for (char ch : digit_text) {
        v = v * 10 + (ch - '0');
        if (v > 2147483648LL) {
            return v;
        }
    }
    return v;
}

TokKind classify_keyword_token(const string& lexeme) {
    if (lexeme == "int") {
        return TokKind::KwInt;
    }
    if (lexeme == "void") {
        return TokKind::KwVoid;
    }
    if (lexeme == "const") {
        return TokKind::KwConst;
    }
    if (lexeme == "if") {
        return TokKind::KwIf;
    }
    if (lexeme == "else") {
        return TokKind::KwElse;
    }
    if (lexeme == "while") {
        return TokKind::KwWhile;
    }
    if (lexeme == "break") {
        return TokKind::KwBreak;
    }
    if (lexeme == "continue") {
        return TokKind::KwContinue;
    }
    if (lexeme == "return") {
        return TokKind::KwReturn;
    }
    return TokKind::Ident;
}

int step_dfa_transition(int state, char character) {
    if (state == 0) {
        switch (character) {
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
    if (state == 6 && character == '=') {
        return 7;
    }
    if (state == 8 && character == '=') {
        return 9;
    }
    if (state == 10 && character == '=') {
        return 11;
    }
    if (state == 12 && character == '=') {
        return 13;
    }
    if (state == 14 && character == '&') {
        return 15;
    }
    if (state == 16 && character == '|') {
        return 17;
    }
    return -1;
}

/*  pos 处一个完整字符的字节数. 首字节是合法的 UTF-8 前缀且后续字节齐全时返回序列长度,
    否则返回 1, 让错误恢复只消费一个字节. */
int measure_character_byte_length(string_view source, int pos) {
    const unsigned char lead_byte = (unsigned)(source[pos]);
    int byte_length = 0;
    if (lead_byte < 0x80) {
        return 1;
    }
    if ((lead_byte & 0xE0) == 0xC0) {
        byte_length = 2;
    } else if ((lead_byte & 0xF0) == 0xE0) {
        byte_length = 3;
    } else if ((lead_byte & 0xF8) == 0xF0) {
        byte_length = 4;
    } else {
        return 1;
    }
    if (pos + byte_length > (int)source.length()) {
        return 1;
    }
    for (int index = 1; index < byte_length; ++index) {
        if (((unsigned)(source[pos + index]) & 0xC0) != 0x80) {
            return 1;
        }
    }
    return byte_length;
}

/*  非法字符在报错里的写法: 反斜杠写两次, 单引号改用双引号括起, 其余原样夹一对单引号. */
string format_illegal_character(const string& character) {
    if (character == "'") {
        return "\"'\"";
    }
    if (character == "\\") {
        return "'\\\\'";
    }
    return "'" + character + "'";
}

ScanResult scan_next_token(string_view source, int pos, int line, int col,
                           Diagnostics& diagnostics) {
    // 跳过空白与注释; 若已到末尾, 下面的 pos >= length 分支会返回 Eof.
    skipsth(source, pos, line, col, diagnostics);
    const int length = source.length();
    const int start = pos;
    const SourceLocation loc = {line, col};
    Token token;
    token.location = loc;

    if (pos >= length) {
        token.kind = TokKind::Eof;
        return {token, pos, line, col};
    }

    // 标识符: 首字符是字母或下划线, 后面可以跟数字.
    const char character = source[pos];
    if (std::isalpha((unsigned)(character)) || character == '_') {
        token.lexeme = scanid(source, pos, col);
        token.kind = classify_keyword_token(token.lexeme);
        return {token, pos, line, col};
    }

    if (std::isdigit((unsigned)(character))) {
        token.lexeme = scanint(source, pos, col);
        token.kind = TokKind::IntConst;
        token.value = parseint(token.lexeme);
        return {token, pos, line, col};
    }

    // 运算符与界符: 跑 DFA, 记住最后一次接受的状态, 供最长匹配回退.
    // 只有这里需要 advance.
    int current_state = 0;
    bool has_accepted = false;
    int accepted_state = 0;
    int accepted_pos = 0;
    int accepted_line = 0;
    int accepted_col = 0;
    while (pos < length) {
        const int next_state = step_dfa_transition(current_state, source[pos]);
        if (next_state == -1) {
            break;
        }
        current_state = next_state;
        advance(source, pos, line, col);
        if (dfa_accepting_kinds[current_state] != TokKind::Error) {
            has_accepted = true;
            accepted_state = current_state;
            accepted_pos = pos;
            accepted_line = line;
            accepted_col = col;
        }
    }

    if (has_accepted) {
        pos = accepted_pos;
        line = accepted_line;
        col = accepted_col;  // 回退到最后接受的位置
        token.kind = dfa_accepting_kinds[accepted_state];
        token.lexeme = string(source.substr(start, pos - start));
        return {token, pos, line, col};
    }

    // 非法字符: 报错后整字符消费掉, 否则外层会卡在原地反复报同一个字符.
    const int byte_length = measure_character_byte_length(source, start);
    const string illegal_character_text = string(source.substr(start, byte_length));
    const string illegal_character_message =
        "illegal character " + format_illegal_character(illegal_character_text);
    diagnostics.report_error(loc, illegal_character_message);
    pos = start;
    line = loc.line;
    col = loc.column;
    for (int index = 0; index < byte_length; ++index) {
        advance(source, pos, line, col);
    }
    token.kind = TokKind::Error;
    return {token, pos, line, col};
}

bool valid(TokKind kind) {
    return kind != TokKind::Error;
}

vector<Token> tokenize_source_text(string_view source, Diagnostics& diagnostics) {
    // CRLF / CR 先统一成 LF
    string normalized_source;
    int length = source.length();
    for (int index = 0; index < length; index++) {
        if (source[index] == '\r') {
            normalized_source += '\n';
            if (index + 1 < length && source[index + 1] == '\n') {
                index++;
            }
        } else {
            normalized_source += source[index];
        }
    }
    source = normalized_source;

    // 反复调 scan_next_token 直到扫出 Eof.
    int pos = 0;
    int line = 1;
    int col = 1;
    vector<Token> tokens = {};
    length = source.length();
    while (pos < length) {
        const ScanResult result = scan_next_token(source, pos, line, col, diagnostics);
        const Token& next_token = result.token;
        pos = result.position;
        line = result.line;
        col = result.column;
        if (next_token.kind == TokKind::Eof) {
            break;
        }
        if (valid(next_token.kind)) {
            tokens.push_back(next_token);
        }
    }

    // 循环遇到 Eof 就跳出, 补一个 Eof 收尾, 让 parser 不需要判越界.
    Token eof;
    eof.kind = TokKind::Eof;
    eof.location = {line, col};
    tokens.push_back(eof);
    return tokens;
}

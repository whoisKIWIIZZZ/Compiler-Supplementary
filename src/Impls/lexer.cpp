#include <cctype>

#include "headers/lexer.h"
using namespace std;

inline void advance_source_position(string_view source, int& position, int& line, int& column) {
    if (source[position] == '\n') {
        line++;
        column = 1;
    } else {
        column++;
    }
    position++;
}

void skip_whitespace_and_comments(string_view source, int& position, int& line, int& column,
                                  Diagnostics& diagnostics) {
    const int source_length = source.length();
    while (position < source_length) {
        const char character = source[position];
        if (character == ' ' || character == '\t') {
            position++;
            column++;
        } else if (character == '\n') {
            position++;
            line++;
            column = 1;
        } else if (character == '/' && position + 1 < source_length &&
                   source[position + 1] == '/') {
            // 行注释: 一直读到换行符或文件末尾停下
            while (position < source_length && source[position] != '\n') {
                position++;
                column++;
            }
        } else if (character == '/' && position + 1 < source_length &&
                   source[position + 1] == '*') {
            // 块注释: 先记下起始坐标, 未闭合时报错要用
            const SourceLocation comment_start = {line, column};
            position += 2;
            column += 2;  // "/*"
            while (position < source_length &&
                   !(position + 1 < source_length && source[position] == '*' &&
                     source[position + 1] == '/')) {
                if (source[position] == '\n') {
                    line++;
                    column = 1;
                } else {
                    column++;
                }
                position++;
            }
            if (position >= source_length) {
                diagnostics.report_error(comment_start, "unterminated comment");
                return;
            }
            position += 2;
            column += 2;  // "*/"
        } else {
            return;
        }
    }
}

string scan_identifier_lexeme(string_view source, int& position, int& column) {
    const int token_start = position;
    while (position < (int)source.length() &&
           (std::isalpha((unsigned)(source[position])) || source[position] == '_' ||
            std::isdigit((unsigned)(source[position])))) {
        position++;
        column++;
    }
    return string(source.substr(token_start, position - token_start));
}

string scan_integer_literal(string_view source, int& position, int& column) {
    const int token_start = position;
    while (position < (int)source.length() && std::isdigit((unsigned)(source[position]))) {
        position++;
        column++;
    }
    return string(source.substr(token_start, position - token_start));
}

long long parse_integer_value(const string& digit_text) {
    long long accumulated_value = 0;
    for (char character : digit_text) {
        accumulated_value = accumulated_value * 10 + (character - '0');
        if (accumulated_value > 2147483648LL) {
            return accumulated_value;
        }
    }
    return accumulated_value;
}

TokenKind classify_keyword_token(const string& lexeme) {
    if (lexeme == "int") {
        return TokenKind::KwInt;
    }
    if (lexeme == "void") {
        return TokenKind::KwVoid;
    }
    if (lexeme == "const") {
        return TokenKind::KwConst;
    }
    if (lexeme == "if") {
        return TokenKind::KwIf;
    }
    if (lexeme == "else") {
        return TokenKind::KwElse;
    }
    if (lexeme == "while") {
        return TokenKind::KwWhile;
    }
    if (lexeme == "break") {
        return TokenKind::KwBreak;
    }
    if (lexeme == "continue") {
        return TokenKind::KwContinue;
    }
    if (lexeme == "return") {
        return TokenKind::KwReturn;
    }
    return TokenKind::Ident;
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

/*  position 处一个完整字符的字节数. 首字节是合法的 UTF-8 前缀且后续字节齐全时返回序列长度,
    否则返回 1, 让错误恢复只消费一个字节. */
int measure_character_byte_length(string_view source, int position) {
    const unsigned char lead_byte = (unsigned)(source[position]);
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
    if (position + byte_length > (int)source.length()) {
        return 1;
    }
    for (int index = 1; index < byte_length; ++index) {
        if (((unsigned)(source[position + index]) & 0xC0) != 0x80) {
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

ScanResult scan_next_token(string_view source, int position, int line, int column,
                           Diagnostics& diagnostics) {
    // 跳过空白与注释; 若已到末尾, 下面的 position >= source_length 分支会返回 Eof.
    skip_whitespace_and_comments(source, position, line, column, diagnostics);
    const int source_length = source.length();
    const int token_start = position;
    const SourceLocation token_location = {line, column};
    Token token;
    token.location = token_location;

    if (position >= source_length) {
        token.kind = TokenKind::Eof;
        return {token, position, line, column};
    }

    // 标识符: 首字符是字母或下划线, 后面可以跟数字.
    const char character = source[position];
    if (std::isalpha((unsigned)(character)) || character == '_') {
        token.lexeme = scan_identifier_lexeme(source, position, column);
        token.kind = classify_keyword_token(token.lexeme);
        return {token, position, line, column};
    }

    if (std::isdigit((unsigned)(character))) {
        token.lexeme = scan_integer_literal(source, position, column);
        token.kind = TokenKind::IntConst;
        token.value = parse_integer_value(token.lexeme);
        return {token, position, line, column};
    }

    // 运算符与界符: 跑 DFA, 记住最后一次接受的状态, 供最长匹配回退.
    // 只有这里需要 advance_source_position.
    int current_state = 0;
    bool has_accepted = false;
    int accepted_state = 0;
    int accepted_position = 0;
    int accepted_line = 0;
    int accepted_column = 0;
    while (position < source_length) {
        const int next_state = step_dfa_transition(current_state, source[position]);
        if (next_state == -1) {
            break;
        }
        current_state = next_state;
        advance_source_position(source, position, line, column);
        if (dfa_accepting_kinds[current_state] != TokenKind::Error) {
            has_accepted = true;
            accepted_state = current_state;
            accepted_position = position;
            accepted_line = line;
            accepted_column = column;
        }
    }

    if (has_accepted) {
        position = accepted_position;
        line = accepted_line;
        column = accepted_column;  // 回退到最后接受的位置
        token.kind = dfa_accepting_kinds[accepted_state];
        token.lexeme = string(source.substr(token_start, position - token_start));
        return {token, position, line, column};
    }

    // 非法字符: 报错后整字符消费掉, 否则外层会卡在原地反复报同一个字符.
    const int byte_length = measure_character_byte_length(source, token_start);
    const string illegal_character_text = string(source.substr(token_start, byte_length));
    const string illegal_character_message =
        "illegal character " + format_illegal_character(illegal_character_text);
    diagnostics.report_error(token_location, illegal_character_message);
    position = token_start;
    line = token_location.line;
    column = token_location.column;
    for (int index = 0; index < byte_length; ++index) {
        advance_source_position(source, position, line, column);
    }
    token.kind = TokenKind::Error;
    return {token, position, line, column};
}

bool is_valid_token_kind(TokenKind kind) {
    return kind != TokenKind::Error;
}

vector<Token> tokenize_source_text(string_view source, Diagnostics& diagnostics) {
    // CRLF / CR 先统一成 LF
    string normalized_source;
    int source_length = source.length();
    for (int index = 0; index < source_length; index++) {
        if (source[index] == '\r') {
            normalized_source += '\n';
            if (index + 1 < source_length && source[index + 1] == '\n') {
                index++;
            }
        } else {
            normalized_source += source[index];
        }
    }
    source = normalized_source;

    // 反复调 scan_next_token 直到扫出 Eof.
    int position = 0;
    int line = 1;
    int column = 1;
    vector<Token> tokens = {};
    source_length = source.length();
    while (position < source_length) {
        const ScanResult result = scan_next_token(source, position, line, column, diagnostics);
        const Token& next_token = result.token;
        position = result.position;
        line = result.line;
        column = result.column;
        if (next_token.kind == TokenKind::Eof) {
            break;
        }
        if (is_valid_token_kind(next_token.kind)) {
            tokens.push_back(next_token);
        }
    }

    // 循环遇到 Eof 就跳出, 补一个 Eof 收尾, 让 parser 不需要判越界.
    Token eof;
    eof.kind = TokenKind::Eof;
    eof.location = {line, column};
    tokens.push_back(eof);
    return tokens;
}

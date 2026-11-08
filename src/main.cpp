// : ./compiler (-token | -ast | -ir | -asm) [-opt] < input.c > output
#include <cstring>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>

#include "headers/diagnostics.h"
#include "headers/todo.h"
#include "headers/lexer.h"
#include "headers/parser.h"
#include "headers/ast.h"
#include "headers/sema.h"
#include "headers/ir.h"
#include "headers/irgen.h"

using namespace std;
enum class Mode { None, Token, Ast, Ir, Asm };

int usage() {
    cerr << "usage: compiler (-token | -ast | -ir | -asm) [-opt] < input.c\n";
    return 2;
}



int run(int argc, char** argv) {
    Mode mode = Mode::None;
    bool optimize = false;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "-token") == 0) mode = Mode::Token;
        else if (strcmp(argv[i], "-ast") == 0) mode = Mode::Ast;
        else if (strcmp(argv[i], "-ir") == 0) mode = Mode::Ir;
        else if (strcmp(argv[i], "-asm") == 0) mode = Mode::Asm;
        else if (strcmp(argv[i], "-opt") == 0) optimize = true;
        else return usage();
    }
    if (mode == Mode::None) return usage();

    ios::sync_with_stdio(false);
    
    //读cin里的所有东西到source
    const string source((istreambuf_iterator<char>(cin)), istreambuf_iterator<char>());

    Diagnostics diags;//输出错误的一个helper类

    // pt1->fy
    const vector<Token> tokens = tokenize(source, diags);
    if (mode == Mode::Token) {
        // 词法错误只写 stderr; 合法 Token 照常输出.
        for (size_t i = 0; i < tokens.size(); ++i) {
            if (tokens[i].kind == TokenKind::Eof) break;
            cout << format_token(i, tokens[i]) << '\n';
        }
        diags.print_human(cerr);
        return diags.has_errors() ? 1 : 0;
    }

    //pt2 & 2.5
    CompUnit* unit = parse(tokens, diags);
    if (!diags.has_errors() && kSemaEnabled) check_semantics(unit, diags);
    if (mode == Mode::Ast) {
        if (diags.has_errors()) {
            diags.print_reject(cout);
            diags.print_human(cerr);
            return 1;
        }
        cout << "accept\n";
        return 0;
    }
    if (diags.has_errors()) {
        diags.print_human(cerr);
        return 1;
    }

    //pt3
    Module* m = generate_ir(unit);
    if (!verify_module(m, cerr)) return 3;   // IR 不合法是编译器自己的 bug
    //pt5: if (optimize) 跑 IR 优化, 每个 pass 之后可以再 verify_module
    if (mode == Mode::Ir) {
        print_module(m, cout);
        return 0;
    }

    //pt4 & pt6
    (void)optimize;
    TODO("asm (part 4)");
}

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const NotImplemented& e) {
        cerr << e.what() << '\n';
        return 4;
    }
}

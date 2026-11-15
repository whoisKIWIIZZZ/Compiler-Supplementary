/*  用法: ./compiler (-token | -ast | -ir | -asm) [-opt] < input.c > output.
    源码从 stdin 读, 结果写 stdout, 诊断写 stderr.
    -opt 还没实现时也必须静默接受, 不能往 stdout 写任何提示.
    退出码: 0 正常输出, 1 词法或语法有错, 2 参数错误, 4 遇到未实现的功能.
    注意词法或语法 reject 返回 0, 语义 reject 返回 1; 评测比较 stdout. */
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

using namespace std;
enum class Mode { None, Token, Ast, Ir, Asm };

/*  打印用法到 stderr, 返回退出码 2, 供参数错误时直接返回. */
int usage() {
    cerr << "usage: compiler (-token | -ast | -ir | -asm) [-opt] < input.c\n";
    return 2;
}

/*  跑完整个编译流程

    输入:
      · argc, argv: 命令行参数. 需要且只需要一个模式开关, -opt 可选.
      · stdin: 完整源码.
    过程:
      · 逐个看参数定模式: -token、-ast、-ir、-asm 四选一, -opt 只置优化标志.
        · 遇到不认识的参数, 或看完参数还没定下模式, 调 usage 打印用法后按参数错误返回.
      · 一次性读入 stdin 的全部内容作为源码.
      · 调 tokenize 扫出 Token; -token 模式在这里输出完就返回, 有报错时先按 reject 格式列出.
      · 调 parse 组装 AST; 语义分析已启用且语法无错时, 再调 check_semantics.
      · -ast 模式按有没有报错输出 accept 或 reject 后返回; 其余模式有错就只打诊断.
    输出: 进程退出码.
      · 0 正常输出, 含 -token 与 -ast 输出 reject 的情况; 1 其余模式遇到词法或语法错误.
      · 未实现的功能抛 NotImplemented, 由 main 捕获后转成 4. */
int run(int argc, char** argv) {
    Mode mode = Mode::None;
    [[maybe_unused]] bool optimize = false;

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

    const string source((istreambuf_iterator<char>(cin)), istreambuf_iterator<char>());

    Diagnostics diags;

    // pt1->fy: 以下是第一部分的调用, 到 -token 分支为止.
    const vector<Token> tokens = tokenize(source, diags);
    if (mode == Mode::Token) {
        // 词法错误按 -ast 的 reject 格式写到 stdout, 后面空一行再列合法 Token;
        // 给人看的 error 行仍然只写 stderr, 退出码保持 0, 与评测脚本的期望一致.
        if (diags.has_errors()) {
            diags.print_reject(cout);
            cout << '\n';
        }
        for (size_t i = 0; i < tokens.size(); ++i) {
            if (tokens[i].kind == TokenKind::Eof) break;
            cout << format_token(i, tokens[i]) << '\n';
        }
        diags.print_human(cerr);
        return 0;
    }

    // pt2 & 2.5: 以下是第二部分与 2.5 的调用.
    CompUnit* unit = parse(tokens, diags);
    const bool frontend_errors = diags.has_errors();
    if (!diags.has_errors() && kSemaEnabled) check_semantics(unit, diags);
    if (mode == Mode::Ast) {
        if (diags.has_errors()) {
            diags.print_reject(cout);
            diags.print_human(cerr);
            return frontend_errors ? 0 : 1;
        }
        cout << "accept\n";
        return 0;
    }
    if (diags.has_errors()) {
        diags.print_human(cerr);
        return 1;
    }
    cerr << "requested output mode is not implemented\n";
    return 4;
}

/*  进程入口: 把 NotImplemented 转成退出码 4, 其余退出码由 run() 决定. */
int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const NotImplemented& e) {
        cerr << e.what() << '\n';
        return 4;
    }
}

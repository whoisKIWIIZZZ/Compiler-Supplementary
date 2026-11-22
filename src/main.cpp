/*  用法: ./compiler (-token | -ast | -dump-ast | -ir | -asm) [-opt] < input.c > output.
    源码从 stdin 读, 结果写 stdout, 诊断写 stderr.
    -dump-ast 是调试模式, 不参与评测: 语法无错时把整棵 AST 缩进打印到 stdout.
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
#include "headers/ir.h"
#include "headers/irgen.h"
#include "headers/codegen.h"
#include "headers/mir.h"
#include "headers/dce.h"
using namespace std;
enum class Mode { None, Token, Ast, DumpAst, Ir, Asm };

int report_usage_error() {
    cerr << "usage: compiler (-token | -ast | -dump-ast | -ir | -asm) [-opt] < input.c\n";
    return 2;
}

/*  跑完整个编译流程

    输入:
      · argc, argv: 命令行参数. 需要且只需要一个模式开关, -opt 可选.
      · stdin: 完整源码.
    过程:
      · 逐个看参数定模式: -token、-ast、-dump-ast、-ir、-asm 五选一, -opt 只置优化标志.
        · 遇到不认识的参数, 或看完参数还没定下模式, 调 report_usage_error 打印用法后
          按参数错误返回.
      · 一次性读入 stdin 的全部内容作为源码.
      · 调 tokenize 扫出 Token; -token 模式在这里输出完就返回,
        有报错时先按 reject 格式列出.
      · 调 parse_token_sequence 组装 AST; -dump-ast 只关心语法结构, 不做语义分析;
        其余模式在语义分析已启用且语法无错时, 再调 check_program_semantics.
      · -ast 模式按有没有报错输出 accept 或 reject 后返回; 其余模式有错就只打诊断.
      · -dump-ast 语法无错时调 dump_syntax_tree 把整棵 AST 连同位置缩进打印到 stdout,
        有错时树不完整, 只把诊断写到 stderr 并按词法或语法错误返回 1.
    输出: 进程退出码.
      · 0 正常输出, 含 -token 与 -ast 输出 reject 的情况; 1 其余模式遇到词法或语法错误.
      · 未实现的功能抛 NotImplemented, 由 main 捕获后转成 4. */
int run_compiler_driver(int argc, char** argv) {
    Mode mode = Mode::None;
    bool optimize = false;
    Diagnostics diags;

    // 先确定输出模式, 再读源码.
    for (int i = 1; i < argc; ++i) {
        const char* argument = argv[i];
        if (strcmp(argument, "-token") == 0) {
            mode = Mode::Token;
        } else if (strcmp(argument, "-ast") == 0) {
            mode = Mode::Ast;
        } else if (strcmp(argument, "-dump-ast") == 0) {
            mode = Mode::DumpAst;
        } else if (strcmp(argument, "-ir") == 0) {
            mode = Mode::Ir;
        } else if (strcmp(argument, "-asm") == 0) {
            mode = Mode::Asm;
        } else if (strcmp(argument, "-opt") == 0) {
            optimize = true;
        } else {
            return report_usage_error();
        }
    }

    if (mode == Mode::None) {
        return report_usage_error();
    }

    ios::sync_with_stdio(false);

    // 一次性把 stdin 全部读进来, istreambuf_iterator 到 EOF 自动停止.
    const string source((istreambuf_iterator<char>(cin)), istreambuf_iterator<char>());

    // 第一阶段: 词法分析.
    const vector<Token> tokens = tokenize(source, diags);
    if (mode == Mode::Token) {
        // 词法错误按 -ast 的 reject 格式写到 stdout, 后面空一行再列合法 Token.
        if (diags.has_errors()) {
            diags.print_reject(cout);
            cout << '\n';
        }
        for (size_t i = 0; i < tokens.size(); ++i) {
            if (tokens[i].kind == TokKind::Eof) {
                break;
            }
            cout << format_token(i, tokens[i]) << '\n';
        }
        diags.print_human_readable(cerr);
        return 0;  // return value 以希冀测试点为准
    }

    // 第二阶段: 语法分析; 语义分析已启用且语法无错时再做选做检查.
    Unit* unit = parse_token_sequence(tokens, diags);
    if (!diags.has_errors() && SEMA_ENABLED) {
        check_program_semantics(unit, diags);
    }
    if (mode == Mode::Ast) {
        if (diags.has_errors()) {
            diags.print_reject(cout);
            diags.print_human_readable(cerr);
            return 0;  // return value 以希冀测试点为准
        }
        cout << "accept\n";
        return 0;  // return value 以希冀测试点为准
    }

    // 调试模式: 语法有错说明树不完整, 只报诊断; 无错时把整棵树连同各节点字段打印出来.
    if (mode == Mode::DumpAst) {
        if (diags.has_errors()) {
            diags.print_human_readable(cerr);
            return 1;
        }
        dump_syntax_tree(unit, cout);
        return 0;
    }


    // -ir 与 -asm: 源程序有错时不生成代码, 只报诊断.
    if (diags.has_errors()) {
        diags.print_human_readable(cerr);
        return 1;
    }

    // 第三阶段: AST -> IR.
    Module* m = generate_ir(unit);
    if (!verify_module(m, cerr)) {
        // IR 不合法是编译器自己的 bug.
        return 1;
    }
    // 第五部分: -opt 时跑 IR 优化, 每个 pass 之后再 verify_module 一次.
    if (optimize) {
        run_dce(m);
        if (!verify_module(m, cerr)) {
            return 1;
        }
    }
    if (mode == Mode::Ir) {
        print_module(m, cout);
        return 0;
    }

    // 第四阶段: IR -> RV64GC 汇编. 目标代码优化 (第六部分) 还没做, 先固定走基线流水线.
    generate_assembly(*m, false, cout);
    return 0;
}

int main(int argc, char** argv) {
    try {
        return run_compiler_driver(argc, argv);
    } catch (const NotImplemented& e) {
        cerr << e.what() << '\n';
        return 4;
    }
}

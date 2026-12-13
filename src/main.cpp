/*  用法: ttc (-token | -ast | -dump-ast | -ir | -shape | -deps | -range | -analyze | -py) [-opt] [-dynamic] [-Werror] [-require-main] [文件]
    不给文件时从 stdin 读. 结果写 stdout, 诊断写 stderr.
    退出码: 0 接受, 1 程序有错, 2 参数错误. */
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#include "headers/diagnostics.h"
#include "headers/ir.h"
#include "headers/irgen.h"
#include "headers/lexer.h"
#include "headers/opt.h"
#include "headers/modules.h"
#include "headers/ranges.h"
#include "headers/pygen.h"
#include "headers/sema.h"
#include "headers/shape_rules.h"
using namespace std;

enum class Mode { NONE, TOKEN, AST, DUMP, IR, SHAPE, DEPS, RANGE, ANALYZE, PYTHON };

struct Options {
    Mode mode = Mode::NONE;
    bool optimize = false;
    bool dynamic = false;
    bool werror = false;
    bool require_main = false;
    string path;
};

int report_usage() {
    cerr
        << "usage: ttc (-token | -ast | -dump-ast | -ir | -shape | -deps | -range | -analyze | -py) [-opt] [-dynamic] [-Werror] [-require-main] [file]\n"
           "  -token     词法分析结果\n"
           "  -ast       只判断程序是否合法, 输出 accept 或 reject\n"
           "  -dump-ast  抽象语法树\n"
           "  -ir        带静态形状的 SSA 中间表示\n"
           "  -shape     每个变量推导出的形状\n"
           "  -deps      列出各文件的直接依赖\n"
           "  -range     输出 SSA 值域和下标检查结果\n"
           "  -analyze   输出下标检查结果与统计\n"
           "  -Werror    遇到静态分析警告也拒绝编译\n"
           "  -require-main  要求根模块包含 void main()\n"
           "  -py        生成 PyTorch 源码\n"
           "  -opt       启用优化\n"
           "  -dynamic   不做静态形状检查, 把全部形状标注留到运行时检查\n";
    return 2;
}

/* 解析命令行. 参数不合法时返回 false. */
bool parse_arguments(int argc, char** argv, Options& options) {
    for (int i = 1; i < argc; ++i) {
        const string arg = argv[i];
        if (arg == "-token") {
            options.mode = Mode::TOKEN;
        } else if (arg == "-ast") {
            options.mode = Mode::AST;
        } else if (arg == "-dump-ast") {
            options.mode = Mode::DUMP;
        } else if (arg == "-ir") {
            options.mode = Mode::IR;
        } else if (arg == "-shape") {
            options.mode = Mode::SHAPE;
        } else if (arg == "-py") {
            options.mode = Mode::PYTHON;
        } else if (arg == "-range" || arg == "-analyze") {
            options.mode = arg == "-range" ? Mode::RANGE : Mode::ANALYZE;
        } else if (arg == "-Werror") {
            options.werror = true;
        } else if (arg == "-deps") {
            options.mode = Mode::DEPS;
        } else if (arg == "-require-main") {
            options.require_main = true;
        } else if (arg == "-opt") {
            options.optimize = true;
        } else if (arg == "-dynamic") {
            options.dynamic = true;
        } else if (arg[0] != '-' && options.path.empty()) {
            options.path = arg;
        } else {
            return false;
        }
    }
    return options.mode != Mode::NONE &&
           !((options.mode == Mode::RANGE || options.mode == Mode::ANALYZE) && options.dynamic);
}

/* 按源码顺序列出每个具名张量的形状. */
void print_shapes(const Module* m, ostream& out) {
    for (const Function* f : m->funcs) {
        out << f->name << ":\n";
        for (const Value* arg : f->args) {
            if (arg->type == IRType::TENSOR || arg->type == IRType::INDEX) {
                out << "  " << arg->loc.line << ':' << arg->loc.column << ' ' << arg->name << " : "
                    << format_shape(arg->shape) << '\n';
            }
        }
        for (const BasicBlock* bb : f->blocks) {
            for (const Value* x : bb->insts) {
                const bool tensor = x->type == IRType::TENSOR || x->type == IRType::INDEX;
                if (tensor && !x->hint.empty()) {
                    out << "  " << x->loc.line << ':' << x->loc.column << ' ' << x->name << " : "
                        << format_shape(x->shape) << '\n';
                }
            }
        }
    }
}

/*  跑完整个编译流程

    过程: 词法 -> 语法 -> 语义 -> IR 生成 -> 形状分析 -> 优化 -> 输出.
      · 前一阶段有错就不进入下一阶段, 因为后面的阶段都假定输入合法.
      · dynamic 模式仍然运行形状分析, 但丢弃诊断并保留全部 ASSERT.
    输出: 编译是否成功. 诊断留在 diags 里由调用方打印. */
bool compile_source(SourceManager& sources, const Options& options, Diagnostics& diags) {
    const vector<Token> tokens = tokenize(sources.files[0].text, diags);
    if (options.mode == Mode::TOKEN) {
        for (size_t i = 0; i + 1 < tokens.size(); ++i) {
            cout << format_token(i, tokens[i]) << '\n';
        }
        return !diags.has_errors();
    }

    Unit* unit =
        load_program(sources, tokens, diags, options.mode == Mode::DEPS ? &cout : nullptr);
    if (diags.has_errors()) {
        return false;
    }
    if (options.mode == Mode::DEPS) return true;
    if (options.require_main) {
        bool found = false;
        for (Func* f : unit->funcs)
            found |= f->name == "main";
        if (!found) {
            diags.report_error({}, "运行入口必须定义 void main()");
            return false;
        }
    }
    if (options.mode == Mode::DUMP) {
        dump_syntax_tree(unit, cout);
        return true;
    }

    check_program_semantics(unit, diags);
    if (diags.has_errors()) {
        return false;
    }

    Module* m = generate_ir(unit);
    if (!verify_module(m, cerr)) {
        return false;
    }
    if (options.dynamic) {
        Diagnostics ignored;
        check_shapes(m, ignored);
    } else {
        check_shapes(m, diags);
        bool ranges = options.mode == Mode::RANGE;
        bool analyzing = ranges || options.mode == Mode::ANALYZE;
        if (!diags.has_errors()) {
            if (ranges) {
                for (auto* f : m->funcs)
                    renumber_values(f);
            }
            check_ranges(m, diags, sources, analyzing ? &cout : nullptr, ranges);
        }
        if (diags.has_errors() || (options.werror && !diags.empty())) {
            return false;
        }
        if (analyzing) return true;
        for (Function* f : m->funcs) {
            drop_asserts(f);
        }
    }

    if (options.optimize) {
        optimize_module(m, options.mode == Mode::IR ? &cout : nullptr);
    }
    if (!verify_module(m, cerr)) {
        return false;
    }
    for (Function* f : m->funcs) {
        renumber_values(f);
    }

    if (options.mode == Mode::IR) {
        print_module(m, cout);
    } else if (options.mode == Mode::SHAPE) {
        print_shapes(m, cout);
    } else if (options.mode == Mode::PYTHON) {
        generate_python(m, options.dynamic, cout);
    }
    return true;
}

int main(int argc, char** argv) {
    Options options;
    if (!parse_arguments(argc, argv, options)) {
        return report_usage();
    }

    string source;
    if (options.path.empty()) {
        source.assign(istreambuf_iterator<char>(cin), istreambuf_iterator<char>());
    } else {
        ifstream file(options.path, ios::binary);
        if (!file) {
            cerr << "无法打开文件: " << options.path << '\n';
            return 2;
        }
        source.assign(istreambuf_iterator<char>(file), istreambuf_iterator<char>());
    }

    Diagnostics diags;
    SourceManager sources;
    sources.files.push_back({options.path.empty() ? "<stdin>" : options.path, move(source)});
    const bool accepted = compile_source(sources, options, diags);
    diags.print_report(cerr, sources);
    if (options.mode == Mode::AST) {
        cout << (accepted ? "accept" : "reject") << '\n';
    }
    return accepted ? 0 : 1;
}

/* 诊断信息的收集与输出.
    Diagnostics 收集报错, 再按两种格式输出: 评测用的 reject 行, 给人看的 error 行. */
#pragma once

#include <algorithm>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

/* 记录单点坐标, line 与 column 都从 1 开始. */
struct SourceLocation {
    int line = 1;
    int column = 1;
};

/* 表示单条报错记录的结构体. */
struct Diagnostic {
    SourceLocation loc;
    std::string message;
};

/* 报错的收集容器. 前端各阶段调 report_error 记报错, 最后由 main.cpp 按模式打印. */
class Diagnostics {
  public:
    void report_error(SourceLocation loc, std::string message) {
        diags_.push_back({loc, std::move(message)});
    }

    bool has_errors() const {
        return !diags_.empty();
    }

    const std::vector<Diagnostic>& get_all_diagnostics() const {
        return diags_;
    }

    /*  -ast 失败时的处理. 先往 stdout 写一行 reject, 再按行号升序每行写一个错误.
        每个错误占一行, 格式是 <0-based 行号> [报错信息], 报错信息为空时省略. */
    void print_reject(std::ostream& out) const {
        // 先复制一份再排序, 不改动收集顺序.
        std::vector<Diagnostic> sorted = diags_;
        std::stable_sort(
            sorted.begin(), sorted.end(),
            [](const Diagnostic& a, const Diagnostic& b) { return a.loc.line < b.loc.line; });

        // 逐条输出, 行号按课程规范改用 0 基准.
        out << "reject\n";
        for (const Diagnostic& d : sorted) {
            out << (d.loc.line - 1);
            if (!d.message.empty()) {
                out << ' ' << d.message;
            }
            out << '\n';
        }
    }

    /*  输出便于人类阅读的报错提示, 写到 stderr. 一行一个诊断, 带 1-based 的行列位置.
        形如 error: 3:5: unexpected character. */
    void print_human_readable(std::ostream& err) const {
        for (const Diagnostic& d : diags_) {
            err << "error: " << d.loc.line << ':' << d.loc.column << ": " << d.message << '\n';
        }
    }

  private:
    std::vector<Diagnostic> diags_;
};

//集中打印代码的设计
#pragma once

#include <algorithm>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

//line number
struct SourceLoc {
    int line = 1;
    int column = 1;
};

//trivial
struct Diagnostic {
    SourceLoc loc;
    std::string message;
};

class Diagnostics {
  public:
    void error(SourceLoc loc, std::string message) {
        diags_.push_back({loc, std::move(message)});
    }

    bool has_errors() const {
        return !diags_.empty();
    }

    const std::vector<Diagnostic>& all() const {
        return diags_;
    }

    // -ast 失败时往 stdout 先写一行 reject, 再按行号升序每行写一个错误.
    // 每个错误占一行, 格式是 <0-based 行号> [报错信息]; 报错信息可省略.
    void print_reject(std::ostream& out) const {
        std::vector<Diagnostic> sorted = diags_;
        std::stable_sort(
            sorted.begin(), sorted.end(),
            [](const Diagnostic& a, const Diagnostic& b) { return a.loc.line < b.loc.line; });
        out << "reject\n";
        for (const Diagnostic& d : sorted) {
            out << (d.loc.line - 1);
            if (!d.message.empty()) out << ' ' << d.message;
            out << '\n';
        }
    }

    // 给人看的格式写到 stderr, 一行一个诊断, 带 1-based 的行列位置.
    void print_human(std::ostream& err) const {
        for (const Diagnostic& d : diags_) {
            err << "error: " << d.loc.line << ':' << d.loc.column << ": " << d.message << '\n';
        }
    }

  private:
    std::vector<Diagnostic> diags_;
};

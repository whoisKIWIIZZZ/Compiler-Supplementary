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
    void error(SourceLoc loc, std::string message) {diags_.push_back({loc, std::move(message)});}
    bool has_errors() const { return !diags_.empty(); }
    const std::vector<Diagnostic>& all() const { return diags_; }

    // -ast 失败时的 stdout 格式:
    //   reject
    //   <0-based 行号> <信息>      (按行号升序, 同一行只输出一次)
    void print_reject(std::ostream& out) const {
        std::vector<Diagnostic> sorted = diags_;
        std::stable_sort(sorted.begin(), sorted.end(),
                         [](const Diagnostic& a, const Diagnostic& b) {
                             return a.loc.line < b.loc.line;
                         });
        out << "reject\n";
        int last_line = -1;
        for (const Diagnostic& d : sorted) {
            if (d.loc.line == last_line) continue;
            last_line = d.loc.line;
            out << (d.loc.line - 1) << ' ' << d.message << '\n';
        }
    }

    // 给人看的格式, 写到 stderr.
    void print_human(std::ostream& err) const {
        for (const Diagnostic& d : diags_) {
            err << "error: " << d.loc.line << ':' << d.loc.column << ": "
                << d.message << '\n';
        }
    }

private:
    std::vector<Diagnostic> diags_;
};


#include "headers/diagnostics.h"

#include <algorithm>
#include <utility>

using namespace std;

bool same_loc(SourceLoc a, SourceLoc b) {
    return a.line == b.line && a.column == b.column;
}

void Diagnostics::report_error(SourceLoc loc, string message) {
    for (const Diagnostic& d : diags_) {
        if (d.severity == Severity::ERROR && same_loc(d.loc, loc)) {
            return;
        }
    }
    diags_.push_back({loc, std::move(message), Severity::ERROR});
}

void Diagnostics::report_warning(SourceLoc loc, string message) {
    for (const Diagnostic& d : diags_) {
        if (same_loc(d.loc, loc) && d.message == message) {
            return;
        }
    }
    diags_.push_back({loc, std::move(message), Severity::WARNING});
}

bool Diagnostics::has_errors() const {
    return error_count() > 0;
}

size_t Diagnostics::error_count() const {
    size_t count = 0;
    for (const Diagnostic& d : diags_) {
        if (d.severity == Severity::ERROR) {
            ++count;
        }
    }
    return count;
}

/* 取第 line 行的文本, 行号从 1 开始, 不含换行符. */
string source_line(string_view source, int line) {
    size_t start = 0;
    for (int i = 1; i < line; ++i) {
        size_t next = source.find('\n', start);
        if (next == string_view::npos) {
            return "";
        }
        start = next + 1;
    }

    size_t end = source.find('\n', start);
    if (end == string_view::npos) {
        end = source.size();
    }
    return string(source.substr(start, end - start));
}

void Diagnostics::print_report(ostream& err, string_view source, const string& name) const {
    vector<Diagnostic> sorted = diags_;
    stable_sort(sorted.begin(), sorted.end(), [](const Diagnostic& a, const Diagnostic& b) {
        if (a.loc.line != b.loc.line) {
            return a.loc.line < b.loc.line;
        }
        return a.loc.column < b.loc.column;
    });

    for (const Diagnostic& d : sorted) {
        const char* level = d.severity == Severity::ERROR ? "error" : "warning";
        err << name << ':' << d.loc.line << ':' << d.loc.column << ": " << level << ": "
            << d.message << '\n';

        string text = source_line(source, d.loc.line);
        if (text.empty()) {
            continue;
        }

        // 标记行沿用源码行里的制表符, 保证 ^ 与出错字符对齐.
        string marker;
        for (int i = 0; i + 1 < d.loc.column && i < (int)text.size(); ++i) {
            marker += text[i] == '\t' ? '\t' : ' ';
        }
        err << "    " << text << "\n    " << marker << "^\n";
    }
}

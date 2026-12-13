/*  诊断信息的收集与输出.
    错误表示程序一定有问题; 警告表示静态分析无法证明, 由运行时检查兜底. */
#pragma once

#include <ostream>
#include <string>
#include <string_view>
#include <vector>

/* 记录单点坐标, line 与 column 都从 1 开始. */
struct SourceLoc {
    int line = 1;
    int column = 1;
    size_t file = 0;
};

struct SourceFile {
    std::string name, text;
};

struct SourceManager {
    std::vector<SourceFile> files;
    std::string symbol_prefix;  // 多文件 IR 的内部前缀, 输出诊断时还原模块名
    std::string location(SourceLoc loc) const;
    std::string display(std::string text) const;
};

enum class Severity { ERROR, WARNING };

/* 表示单条诊断记录的结构体. */
struct Diagnostic {
    SourceLoc loc;
    std::string message;
    Severity severity = Severity::ERROR;
};

/* 诊断的收集容器. 各阶段只管记录, 最后由 main.cpp 统一打印到 stderr. */
class Diagnostics {
  public:
    /* 同一位置只保留第一条错误, 避免连锁报错刷屏. */
    void report_error(SourceLoc loc, std::string message);

    /* 记一条"无法证明". 同一位置同一文字只记一次. */
    void report_warning(SourceLoc loc, std::string message);

    bool has_errors() const;
    bool empty() const { return diags_.empty(); }

    std::size_t error_count() const;

    /*  按位置排序输出, 每条诊断先写 文件:行:列: 级别: 信息, 再附源码行与 ^ 标记.
        按 file 索引取回对应源码. */
    void print_report(std::ostream& err, const SourceManager& sources) const;

  private:
    std::vector<Diagnostic> diags_;
};

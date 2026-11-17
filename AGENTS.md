# Compiler-Practice 项目约定

本约定适用于 `pineapplesnow-iii/Compiler-Practice` 仓库的所有分支与协作者（包含团队成员与 AI 编程代理）。

本文档仅约束协作流程、目录结构、代码风格与测试规范，不定义编译器具体的代码接口。命令行参数形式、Token 类别编码以及 AST 与 IR 的数据结构由统一驱动与接口设计文档定义。

---

## 分支管理与提交规范

### 分支模型

- `main` 为主干分支，仅接收合并，禁止直接提交代码。
- 开发分支按阶段建立，命名格式为 `partN-<模块名>`（如 `part1-lexer`、`part2-parser`）；文档与项目配置维护统一使用 `part0-docs` 分支。
- 开发分支须定期同步主干最新变更：
    ```sh
    git fetch origin && git rebase origin/main
    git push origin <分支名>
    ```
- 合并至 `main` 分支统一采用非快进合并（`git merge --no-ff`），保留合并节点以明确阶段交付边界。
- 分支合并前必须满足两项前置条件：本地构建成功，且经过至少一名组员确认。
- 禁止对已推送到远程的分支执行强制推送（`git push --force`）。

### 提交信息规范

提交信息格式统一为 `<阶段>: <简述>`，简述使用简明中文陈述具体变更：

```

part1: 实现标识符与整型常量的词法扫描
part1: 修复多行注释跨行时的状态回退缺陷
docs: 补充 Token 类型名称映射表

```

- 阶段标识限定为：`part1` 至 `part6`、`part0-docs`、`docs`、`build`、`fix`。
- 单次提交仅针对单一变更点；不相关的修改须拆分为多个独立提交。
- 禁止使用 `update`、`fix bug`、`修改` 等缺乏具体信息的提交说明。
- 提交说明正文重点记录修改原因与设计考虑，不重复代码差异已体现的改动细节。

### 提交前检查

每次提交或合并前执行以下自查：

```sh
git status --short            # 检查是否存在未跟踪的临时文件或构建产物
git add -An                   # 预演暂存，核对变更文件列表与体积
du -sh . --exclude=.git       # 检查工作区体积，排查未生效的 .gitignore 规则

```

改动过代码或注释后，再做以下检查：

```sh
# 格式：干跑一遍，期望每个文件都打印 ok，即保存时不会再被改动
for f in 改动过的文件; do clang-format --style=file "$f" | diff "$f" - && echo "$f ok"; done

# 行宽：中文按 2 列计算，整行不超过 99 列
python3 - 文件路径 <<'EOF'
import sys, unicodedata
def width(s):
    return sum(2 if unicodedata.east_asian_width(c) in ('W', 'F') else 1 for c in s)
for i, line in enumerate(open(sys.argv[1], encoding='utf-8'), 1):
    if width(line.rstrip()) > 99:
        print(sys.argv[1], i, width(line.rstrip()))
EOF

```

整行达到 100 列会让 clang-format 放弃紧随其后的整组行尾注释对齐，把 `NAME,    // 说明` 压成 `NAME, // 说明`。块注释续行比 `//` 多占 4 列，正文可用宽度是 95 列。

只改注释的提交，还要用剥离注释后逐字符比对的方式证明代码零改动，再跑构建与回归测试。

---

## 测试与验证规范

### 文件命名契约

测试用例与输出文件命名遵循课程统一标准：

| 阶段               | 编译器输入 | 程序运行输入 | 产出文件 / 期望输出 | 说明                                       |
| ------------------ | ---------- | ------------ | ------------------- | ------------------------------------------ |
| 词法分析           | `*.c`      | —            | `*.token`           | 词法分析 Token 流                          |
| 语法分析与选做语义 | `*.c`      | —            | `*.check-ast`       | 语法检查结果（accept / reject 及错误行号） |
| 中间表示生成       | `*.c`      | —            | `*.ll` / `*.opt.ll` | 中间代码表示（供本地调试）                 |
| 目标代码生成       | `*.c`      | `*.in`       | `*.s`               | RV64GC 目标汇编代码                        |
| 完整执行验证       | `*.c`      | `*.in`       | `*.out`             | 链接 `libtoyc.a` 后的程序标准输出          |

### 测试用例

- 最小验证用例（单用例对应单一语言规则或边界情况）存放在 `tests/` 目录的对应子目录下，纳入版本控制。
- 每个输入源文件（`*.c`）配对存放对应的期望输出基准文件（如 `*.token`、`*.check-ast`、`*.out`），作为自动化比对的断言依据。
- 批量性能测试与压力测试数据不纳入版本控制，仅保存在本地并通过 `.gitignore` 规则忽略。暂时没有。

测试脚本为 `scripts/test.py`，使用 `python3 scripts/test.py` 执行，标准输出中只有测试通过/未通过，详细信息存储在日志文件 `tests/*.log` 中。可选的参数有：

```sh
python3 scripts/test.py                  # 依次跑三类
python3 scripts/test.py -token           # 只跑词法
python3 scripts/test.py -ast             # 只跑语法与选做语义
python3 scripts/test.py -asm             # 功能 + 性能，性能默认加 -opt
python3 scripts/test.py -asm --no-opt    # 性能用例也不加 -opt
python3 scripts/test.py -asm tests/codegen/functional/f01_minimal.c
python3 scripts/test.py -token -v --keep # 保留汇编与可执行文件

```

### 阶段回归验证

- 合并至 `main` 分支前，必须运行全量回归测试，确保新修改未破坏既有测试用例。
- 构建参数统一为 `-Wall -Wextra`；开发阶段禁止启用 `-Werror`，避免单个模块的警告阻断其他人构建。
- 完成目标代码生成（第 4 阶段）后，每次合并前必须完成全链路验证：
  `*.c`（源文件）→ `./compiler -asm`（生成汇编）→ 交叉链接 `libtoyc.a` 生成二进制 → `qemu-riscv64` 运行并传入 `*.in` → 比对 `*.out` 输出结果并检查程序退出码。

---

## 代码风格与编程规范

### 标识符命名

全项目统一遵循以下命名约定：

| 目标对象                             | 命名形式                          | 示例                                                      |
| ------------------------------------ | --------------------------------- | --------------------------------------------------------- |
| 类型名（类、结构体、枚举、类型别名） | `PascalCase`                      | `Token`、`BasicBlock`、`SymbolTable`、`SemanticChecker`   |
| 函数名、变量名、局部对象             | `snake_case`                      | `declare_symbol_in_scope`、`line_number`、`current_scope` |
| 常量、宏、枚举常量                   | `UPPER_SNAKE_CASE`                | `MAX_TOKEN_LENGTH`、`DEFAULT_BUFFER_SIZE`                 |
| 源文件与头文件                       | `snake_case.h` / `snake_case.cpp` | `token_stream.cpp`、`ast_node.h`                          |
| 类与结构体的私有成员变量             | 结尾添加下划线 `snake_case_`      | `line_number_`、`source_buffer_`、`scopes_`               |

命名须同时满足**完整性**与**自解释性**，宁可名称长一些，也禁止为了省字符而牺牲信息量：

- **使用完整英文单词**：避免自造或非通用缩写（例如使用 `lexeme` 而非 `lex`，使用 `current_line` 而非 `cur_line`，禁用 `skipsth`、`tmp`、`info` 等无明确含义的词）。
- **类名须体现具体职责与领域实体**：避免使用 `Manager`、`Helper`、`Handler`、`Processor` 等空泛词汇（例如使用 `SemanticChecker`、`SymbolScope`、`AstTypeResolver`，而非 `Checker` 或 `ScopeHelper`）。
- **函数名须组合 2～3 个（必要时可更多）小写英文单词**：以 `_` 连接，做到仅看函数名即可知道动作、操作对象或前置条件，不依赖跳转查看函数体：
- 普通操作函数采用 `<动词>_<宾语>[_<限定>]` 结构（例如 `declare_symbol_in_scope`、`lookup_symbol_in_all_scopes`、`check_binary_expression_type`、`skip_whitespace_and_comments`，而非 `declare`、`lookup`、`check`、`skip`）。
- 返回 `bool` 的判断函数统一以 `is_`、`has_`、`can_`、`should_` 开头（例如 `is_declared_in_current_scope`、`has_valid_return_statement`）。

### 代码格式与排版

- 文本文件编码统一为 UTF-8，换行符统一为 LF（禁止提交 CRLF 换行符）。
- 函数与控制结构的大括号与声明同行（Attach），由 `.clang-format` 的 `BreakBeforeBraces: Attach` 保证。
- `#include` 顺序：当前源文件对应的头文件 → C/C++ 标准库头文件 → 外部第三方库头文件 → 项目内部其他头文件；不同类别之间空一行分隔。

### 代码可读性与展开原则

代码编写遵循**直白展开优先于紧凑炫技**（“笨一点没关系，要的是可读性”），确保协作者与 AI 代理无需脑内拆解表达式即可扫读理解：

- **禁止单行高密度链式写法**：禁止将多层容器访问、原地插入与返回值解包压缩进同一行表达式（如 `scopes_.back().emplace(name, symbol).second`）。复杂操作必须拆成多个独立步骤，先用命名清晰的局部变量承接中间状态，再进行判断或修改。
- **控制流强制换行与花括号**：`if`、`else`、`for`、`while` 等控制语句的分支体严禁与条件写在同一行（禁止 `if (cond) return true;`），必须换行并使用花括号 `{}` 包裹。
- **按逻辑步骤空行留白**：函数体内部按“获取上下文 → 条件检查/早退 → 核心修改 → 返回结果”分段，不同步骤之间用空行隔开，避免代码紧凑堆叠。
- **用直观步骤代替技巧性注释**：不要写紧凑代码再靠行尾注释解释 C++ 库函数返回值细节（如解释 `emplace` 返回 `pair<iterator, bool>`）；应改用语义直观的常规写法（如先 `find` 检查、再 `insert` 插入），并在关键步骤上方用简短 `//` 注释说明业务意图。

**反例（过于紧凑、依赖注释解释语法技巧）：**

```cpp
bool SemanticChecker::declare(const std::string& name, const Symbol& symbol) {
    if (scopes_.back().emplace(name, symbol).second) return true;//对unorderedmap的emplace操作会返回pair<iterator, bool>

```

**正例（命名清晰、分步拆解、留白与意图注释清楚）：**

```cpp
bool SemanticChecker::declare_symbol_in_scope(const std::string& name,
                                              const Symbol& symbol) {
    // 先拿到当前的作用域, 看看里面有没有这个名字.
    auto& current_scope = scopes_.back();

    if (current_scope.find(name) != current_scope.end()) {
        // 找到了, 说明重复声明了.
        return false;
    }

    // 没有找到, 说明是新变量, 那就插进去.
    current_scope.insert({name, symbol});

    return true;
}

```

### 标准库使用

- 标准库已有等价设施时直接调用，不自己重写。字符分类用 `<cctype>`，不手写 `isLetter` 与 `isDigit`。
- 传给 `<cctype>` 函数的字符实参先转 `unsigned char`，再传入。负值实参是未定义行为，UTF-8 源码的每个字节都会走到这条路径。

### 头文件规范

- 头文件后缀统一为 `.h`。
- 使用 `#pragma once` 防止重复包含，不使用宏卫士。
- 头文件仅放置接口声明，类成员与函数的具体实现均放置于 `.cpp` 源文件中。
- 类型定义（`struct`、`enum`、`class`）、函数声明、`inline constexpr` 常量表放 `.h`；函数体放 `.cpp`。参照 `src/headers/ast.h` 与 `src/Impls/ast.cpp` 的分工。
- 多个翻译单元共享的常量表用 `inline constexpr` 定义在头文件里，不写 `extern` 声明再加一份 `.cpp` 定义。参照 `src/headers/lexer.h` 里的 `dfa_kind`。

### 注释规范

注释按位置分成两类。用哪一类看注释在哪儿，不看写的是什么。

**声明头注释用块注释**

文件头、结构体、枚举、函数、文件作用域的对象声明，正上方的注释一律写成 `/* */`。

单行的写法：

```cpp
/* 记录单点坐标, line 与 column 都从 1 开始. */
struct SourceLoc {

```

多行的写法：正文从 `/*` 所在行的两个空格之后开始，后续每行与第一行正文左对齐，`*/` 收在最后一行的正文末尾。

```cpp
    /*  -ast 失败时的处理. 先往 stdout 写一行 reject, 再按行号升序每行写一个错误.
        每个错误占一行, 格式是 <0-based 行号> [报错信息], 报错信息为空时省略. */
    void print_reject(std::ostream& out) const {

```

续行的缩进量是所在行的缩进加 4 格。不写成每行以 `*` 开头的形式。

块注释里的文法产生式、Token 输出样例、状态表这类表格整块保留对齐，不拆成散句。

**函数内部的注释用行注释**

函数体内的注释一律用 `//`，只写在关键逻辑节点上：状态迁移分支、数据流方程计算点、栈帧重分配处、错误恢复点、跳过输入的位置。每条写清这一步在做什么、走到这里说明处于什么状态。

结构体与枚举内部的成员注释、行尾注释也用 `//`。

`// clang-format off` 与 `// clang-format on` 必须保持 `//`，clang-format 不认块注释形式的标记，且标记所在行后面不能跟任何文字。

**内容**

- 函数注释写：做什么、参数含义、返回值、失败时的行为。
- 复杂算法（有限自动机构造、文法消除左递归、寄存器分配）在头部写明算法名称与依据，再在函数内部节点上加 `//` 注释。
- 注释按语义断行：一行写一个完整的句子或一个完整的判断，不把一个句子拆成几行。
- 标点用半角：句末写 `.`，句内停顿写 `,`，引出说明写 `:`，括号写 `()`，不写全角 `。，：；（）`。顿号 `、` 保留全角，它是中文列举专用符号，没有对应的半角写法。
- 禁止无意义的语法复述注释（例如 `i++; // i 加 1` 或解释标准库函数返回 `pair<iterator, bool>` 这类语言细节）。
- 鼓励在分步逻辑节点前用简短 `//` 注释点明当前步骤的业务意图与状态假设（例如说明“这一步要检查什么”、“走到这里说明处于什么状态”），帮助读者快速扫读逻辑脉络。

**复杂函数的算法说明**

复杂度不低于 `src/Impls/lexer.cpp` 里 `scan_next_token` 的函数，注释写成标题加「输入 / 过程 / 输出」三段，过程用缩进的项目符号分步。判据是有没有多步状态推进、回退或错误恢复，不看行数：`dfa_step` 分支虽多但只是查表，不适用这套写法。

```cpp
/*  跳过空白与注释

    输入:
      · s: 整个源文本.
      · p, l, c: 当前位置与它的行列号; 三个都是引用, 函数就地改写.
    过程: 反复看 s[p], 直到遇到既不是空白也不是注释开头的字符.
      · 空格与制表符: p 与 c 各加 1.
      · 行注释: 吃掉两个斜杠之后到行尾之前的所有字符, 不消费那个换行.
    输出: 无返回值. 出口时 p, l, c 指向下一个 Token 的首字符, 或文件末尾. */
void skip_whitespace_and_comments(string_view s, int& p, int& l, int& c, Diagnostics& diags);

```

其余函数按「显然则省略」处理，写一两句说明做什么、失败时怎么办，或直接不写。

**声明与注释的对应**

声明与实现分离时，注释跟着声明走：写在头文件的声明上方，`.cpp` 的定义处不重复。函数体内的节点注释留在 `.cpp`，不搬进头文件。

**宽度与排版**

- `.clang-format` 里 `ReflowComments` 必须保持 `false`。改成 `true` 会让 clang-format 重新折行块注释，正文对齐被打散。

### 错误处理规范

- 编译器前端与分析阶段禁止使用 C++ 异常机制（`try-catch-throw`）。
- 语法与语义错误采用错误收集机制（如通过错误列表或状态结构返回），确保在发现错误后能继续推进后续分析以收集完整诊断信息。
- 诊断与错误信息必须输出至标准错误流（stderr），禁止混入标准输出流（stdout）。

### 文件与文档命名

- 代码源文件统一使用小写拉丁字母及下划线命名（`snake_case`）；单一源文件专注实现明确功能，避免创建职责不明的大型通用工具文件（如无具体职责划分的 `utils.cpp`）。
- 团队说明文档（位于 `docs/team/`）采用中文语义化标题命名（如 `课程要求.md`、`Toy-C语法规范.md`）。
- 文档正文首段应直接陈述该文档的目的、适用范围与解决的问题，避免空泛的前言陈述。

---

## 规范差异与注意事项

以下列出历史参考课件与官方当前生效规范之间的差异，开发时统一以官方站点规范为准：

| 差异项目           | 表现形式                                                                                  | 规范标准与处理方案                                                             |
| ------------------ | ----------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------ | -------------------- | ----------------------------------------------------------------------------------------------------------------------- |
| NUMBER 终结符正则  | 早期课件 PDF（第 8、9 页）定义为 `-?(0                                                    | [1-9][0-9]\*)`，包含负号前缀                                                   | 官方站点已更正为 `(0 | [1-9][0-9]\*)`（不含负号）。负号统一由语法分析作为一元表达式运算符处理。严格以官方站点 `/docs/reference/grammar` 为准。 |
| 变量初始化语义约束 | 课件 PDF 描述为“每个变量声明语句只声明一个变量，且必须带有初始化表达式”                   | 官方文档与文法明确允许局部变量省略初始值（`int a;`）。以官方站点为准。         |
| 文法定义文字笔误   | 部分课件与自建文法笔记中存在开始符号误写为 `CompUint`、注释符号被 Markdown 转义丢失等情况 | 开始符号为 `CompUnit`。文法定义直接以官方站点 `/docs/reference/grammar` 为准。 |
| 目录结构说明       | 指南环境搭建页中的目录树仅为示例                                                          | 实际项目结构以仓库根目录 `README.md` 的目录规范及希冀评测要求为准。            |
| 错误诊断行号基准   | 编译错误报告行号以 0 为起始基准（Line 0），与常见文本编辑器的 1 开始计数不同              | 错误诊断输出严格遵循课程统一驱动接口与语法规范定义的 0 基准行号要求。          |

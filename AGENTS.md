# Compiler-Practice 项目约定

## 项目是什么

ToyC 源程序 → RV64GC 汇编 → 链接 `libtoyc.a` → `qemu-riscv64` 执行。一个学期一个仓库，六个部分：

| 部分 | 分支名 | 交付什么 |
|---|---|---|
| 1 词法分析 | `part1-lexer` | 字符流切成 Token 流 |
| 2 语法分析 | `part2-parser` | Token 流构建抽象语法树 |
| 选做 语义分析 | `part2-semantic` | 作用域、类型、控制流检查（与第 2 部分共用一次提交） |
| 3 中间代码生成 | `part3-ir` | 抽象语法树降到中间表示，含符号表与作用域栈 |
| 4 目标代码生成 | `part4-codegen` | 中间表示降到 RV64GC 汇编，含调用约定、栈帧、寄存器分配 |
| 5 中间代码优化 | `part5-ir-optimization` | 数据流分析，传 `-opt` 时启用 |
| 6 目标代码优化 | `part6-target-optimization` | 窥孔优化，传 `-opt` 时启用 |

第 4 部分做完就能链接运行时库跑出可运行基线；第 5、6 部分可以薄做，但必须能静默接受 `-opt`。

第 12 周阶段检查、第 17 周最终检查，每次小组自述 10 分钟 + 提问 10 分钟。日期等助教通知，填进 `docs/team/status.md`。

### 官方入口

站点 <https://lightsmilew.github.io/compiler-principles/>，已经将所有内容下载。路径如下：

| 要查什么 | 路径 |
|---|---|
| 环境与工具链 | `/docs/guide/environment` |
| ToyC 词法与文法约定（语言定义的唯一权威） | `/docs/reference/grammar` |
| 统一驱动接口、代码规范、验收方式 | `/docs/guide/workflow` |
| 评分标准 | `/docs/guide/grading` |
| 希冀提交与评测 | `/docs/guide/submission` |
| 实验报告与提交规范 | `/docs/guide/report` |
| 六个实验部分正文 | `/docs/labs/part1-lexer` … `/docs/labs/part6-target-optimization` |
| 资源下载（报告模板、`libtoyc.a`） | `/docs/reference/downloads` |

课程组提供的原件（站点 markdown 源、报告模板、PDF）在 `docs/course/`，取法和更新命令见那里的 `README.md`。

---

## 分支与提交

`main` 只接受合并，不直接开发。每部分一条分支，文档工作在 `part0-docs`。

```sh
git fetch origin && git rebase origin/main   # 在开发分支上随时同步
git push origin <分支名>
```

合并到 `main` 用 `git merge --no-ff`，保留合并点，助教能看出阶段边界。合并前构建通过，且至少一个人看过。

提交信息格式 `<部分>: <简述>`，中文一句话：

```
part1: 实现标识符与数字常量的扫描
part1: 修复注释跨行时的状态回退缺陷
docs: 补 Token 类型名对照表
```

部分名用 `part1`…`part6`、`part0-docs`、`docs`、`build`、`fix`。一个提交做一件事，三个不相干的东西拆三个提交。
不写 `update`、`fix bug`、`修改` 这种说不清内容的简述。正文写为什么改，不写改了什么——diff 里有。

已推送的分支不要 force push；确需改写历史先确认没别人在用。

提交前：

```sh
git status --short            # 有没有不该入库的
git add -An                   # 预演，看条目数和体积
du -sh . --exclude=.git       # 体积异常大 = 有 .gitignore 规则没生效
```

---

## 目录规范

```
Compiler-Practice/
├── AGENTS.md                  # 本文件
├── README.md                  # 架构说明、构建与运行命令
├── CMakeLists.txt             # 构建配置在根目录（Makefile / pom.xml 等同理）
├── .gitignore
├── .editorconfig
├── .clang-format
├── src/                       # 代码
├── grammar/                   # 用生成器时才建：.g4 / .l / .y
├── scripts/                   # 自测、构建、比对输出的脚本（入库）
├── tests/                     # 测试用例，按部分分子目录
├── docs/                      # 文档，两分支见下
│   ├── course/                # 课程组提供的原件：站点 markdown 源、报告模板、PDF（只有 README 入库）
│   └── team/                  # 我们自己写的：约定、课程要求、决策记录、进度
├── third_party/
│   └── toyc/libtoyc.a         # 课程提供，不入库
└── build/                     # 构建产物，不入库
```

`docs/` 下只分两支，新文档进来先想清是哪一支：

| 目录 | 装什么 | 谁写的 | 入库 |
|---|---|---|---|
| `docs/course/` | 站点 markdown 源、报告模板、QEMU 调试指南、参考 PDF、任务介绍 PDF | 课程组 | 只有 `README.md`。其余由同级 `.gitignore` 挡住，各自本地拉一份 |
| `docs/team/` | 协作约定、课程要求速查、决策记录、进度、自己整理的说明 | 我们 | 是 |

`third_party/` 只放第三方二进制和它自己的东西，不混我们的文档。

禁放：

- 构建产物 `build/`、`a.out`、`*.o`、`*.class`、无后缀可执行文件 `input`
- 课程库 `third_party/toyc/libtoyc.a`
- IDE 本地配置 `.vscode/`、`.idea/`、`*.swp`
- 本地缓存、下载的压缩包、解压出的第三方源码树
- 密钥、令牌、`~/.ssh` 的任何内容

命名：

- **代码文件**全小写拉丁字母，用 `-` 或 `_` 连接，不用空格和中文。一个文件做一件事，别造 `utils.cpp` 这种什么都往里装的。
- **文档文件**按标题命名，可以用中文（`课程要求速查.md`）。

---

## 测试与自测

文件命名跟官方一致，便于和助教脚本对比：

| 阶段 | 输入 | 程序运行输入 | 期望输出 |
|---|---|---|---|
| 词法 | `*.c` | — | `*.token` |
| 语法与选做语义 | `*.c` | — | `*.check-ast` |
| 中间表示 | `*.c` | — | `*.ll` / `*.opt.ll` |
| 汇编 | `*.c` | `*.in` | `*.s` |
| 全流程 | `*.c` | `*.in` | `*.out` |

放哪：

- 最小复现用例（一个用例只验一条规则）放 `tests/part1-lexer/` 这类按部分分的子目录，**入库**，整个 `tests/` 控制在 5 MB 内。
- 每个用例配同名期望输出（`name.c` → `name.token` / `name.check-ast` / `name.out`），不跑程序也能看出正确应该长什么样。
- 大批量测试数据不入库，放本地，用 `.gitignore` 挡住。官方只说"测试文件无需上传"，不是禁止——小的复现用例留着对答辩有好处，能当场跑给助教看。
- 生成与比对脚本放 `scripts/`，入库，不写死绝对路径。

合并到 `main` 前跑一遍最小回归，确认前几部分没被改坏。第 4 部分之后还要验完整链路：
源文件 → 汇编 → 链接 `libtoyc.a` → `qemu-riscv64` 运行 → 比对 `*.out`。

---

## 代码风格（不含接口定义）

课程要求同一项目内风格一致，以下是全组唯一的答案：

| 对象 | 规则 | 例子 |
|---|---|---|
| 类型名（类、结构体、枚举） | `PascalCase` | `Token`、`BasicBlock` |
| 函数、变量 | `snake_case` | `next_token`、`line_no` |
| 常量 | `UPPER_SNAKE_CASE` | `MAX_TOKEN_LEN`、`EOF` |
| 文件名 | `snake_case.h` / `snake_case.cpp` | `token_stream.cpp` |
| 私有成员 | 尾部下划线 | `line_no_` |

用完整词，不缩写：`lexeme` 不写 `lex`，`current_line` 不写 `cur_line`。

排版：

- 缩进 4 空格，不用制表符
- 行宽 100
- UTF-8，LF 换行（别让 Windows 的 CRLF 进仓库）
- 大括号独占一行
- `#include` 顺序：本文件的头文件 → 标准库 → 第三方 → 本项目其他头文件，组间空一行

头文件：后缀 `.h`，`#pragma once`，不写包含保护宏；只放声明，实现放 `.cpp`；不 `using namespace std;`，写 `std::`。

注释：函数上方写做什么、参数含义、失败返回什么。
复杂算法/函数（状态机构造、寄存器分配）在函数上方写明算法名和依据，并在函数内部的关键节点处使用注释作为人类阅读与理解代码的“锚点”。

不写 `@author`，不写"由某某创建"。

版本：

| 项 | 版本 | 约束 |
|---|---|---|
| C++ | C++17 | 评测机按这个标准构建，不用 C++20 特性 |
| CMake | `cmake_minimum_required(VERSION 3.20)` | 下限写 3.20，不用 4.x 才有的写法 |
| gcc / g++ | 13.3.0 | 容器内实测 |
| ANTLR（若使用） | 4.13.1 | 生成器与 C++ 运行库版本必须一致 |
| 交叉工具链 | `riscv64-unknown-elf-gcc` 13.2.0 | `-march=rv64gc -mabi=lp64d` |
| 模拟器 | `qemu-riscv64` 8.2.2 | |

警告开 `-Wall -Wextra`，**不加** `-Werror`：并行开发时一个人的警告会卡住别人的构建。

错误处理用返回值或错误列表，**不用异常**——编译器要收集多个错误继续往下走。错误信息写标准错误，不写标准输出。

---

## 文档规范

每份文档第一段直接回答"这份文件解决什么问题"，不写"随着项目的发展"这种开场，读者三行内要能决定继不继续读。

---

## 已知的坑

只记官方材料互相矛盾、或容易照抄出错的地方。接口细节看官方页面。

| 坑 | 表现 | 怎么办 |
|---|---|---|
| PDF 是旧版 | PDF 第 8、9 页 `NUMBER` 正则带 `-?`，站点已改成不带符号 | 以站点 `/docs/reference/grammar` 为准 |
| PDF 与站点对变量初始化要求不一致 | PDF 说"必须带初始化"，站点明确允许省略 | 以站点为准 |
| 抄写的文法文件有笔误 | 仓库里的 `grammar.md` 写了 `CompUint`（应为 `CompUnit`），注释符号被 markdown 吃掉 | 引用文法直接抄站点页面，不要转手 |
| 指南的目录是示例 | 指南第七步的树只是示例，课程提交要求才有硬约束 | 以本文件「目录规范」为准 |
| 行号计数起点 | 报错行号与人的直觉不同 | 见官方语法规范 |

---

## 待定项

定了就写进这里，并补一份 `docs/team/decisions/`。

| 决策项 | 建议默认 | 状态 |
|---|---|---|
| 前端路线：手写词法 + 递归下降 / Flex + Bison / ANTLR 4.13.1 生成 C++ | 手写 | 待定 |
| 中间表示形式：三地址码 + SSA / 简化树 | 待定（第 5 部分能不能做取决于此） | 待定 |
| 选做的语义分析做不做 | 做（答辩加分，与第 2 部分共用一次提交） | 待定 |
| `src/` 下是否增设 `driver/` 目录 | 由接口负责人定 | 待定 |
| 是否加 `commit-msg` 钩子检查提交信息格式 | 加 | 待定 |
| 第 12 周阶段检查的具体日期 | 等助教通知 | 待定 |
| 根 `.gitignore` 是否补 `tests/bulk/`、`a.out`、`*.class`、`input`、`.vscode/`、`*.swp` | 补 | 待定 |
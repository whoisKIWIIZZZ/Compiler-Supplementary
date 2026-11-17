# ToyC 编译器（Pineapple-Snow-iii）

## 项目概述

本项目为武汉大学计算机学院《编译系统实践》课程实验。目标为实现一个针对 ToyC 语言的编译器，将源程序编译为 RISC-V 64（RV64GC）汇编代码，链接课程静态运行时库 `libtoyc.a`，并在 `qemu-riscv64` 模拟器中执行验证。

项目开发包含 6 个核心阶段与 1 个选做阶段，对应分支与阶段目标如下：

| 阶段 | 分支名称 | 阶段目标与交付产出 |
|---|---|---|
| 1. 词法分析 | `part1-lexer` | 扫描源代码字符流，输出标准化 Token 序列 |
| 2. 语法分析 | `part2-parser` | 解析 Token 序列，构建抽象语法树（AST） |
| 选做. 语义分析 | `part2-semantic` | 作用域检查、类型检查与控制流验证（与语法分析共用接口与提交） |
| 3. 中间代码生成 | `part3-ir` | 遍历 AST 生成中间表示（IR），维护符号表与作用域栈 |
| 4. 目标代码生成 | `part4-codegen` | 将 IR 转换为 RV64GC 汇编，处理指令选择、栈帧布局与寄存器分配 |
| 5. 中间代码优化 | `part5-ir-optimization` | 数据流分析与 IR 级代码优化（传入 `-opt` 参数时启用） |
| 6. 目标代码优化 | `part6-target-optimization` | 汇编级窥孔优化与指令调整（传入 `-opt` 参数时启用） |

完成第 4 阶段后即可生成完整可运行的汇编程序。编译器必须支持 `-opt` 命令行参数；即使暂未实现具体优化算法，也必须静默接受该参数并输出正确的基本汇编代码。

## 目录结构

```
Compiler-Practice/
├── AGENTS.md                  # 团队协作与代码编程规范
├── README.md                  # 项目概述与目录说明
├── CMakeLists.txt             # CMake 构建配置文件
├── .gitignore                 # Git 忽略规则配置
├── .editorconfig              # 编辑器格式化配置
├── .clang-format              # C++ 代码格式化规则
├── src/                       # 编译器源代码目录
├── grammar/                   # 词法/语法生成器定义文件（.g4 / .l / .y）
├── scripts/                   # 构建、自测与结果比对脚本
├── tests/                     # 测试用例目录
├── docs/                      # 文档目录
│   ├── course/                # 课程官方资料与站点镜像（原件不入库）
│   └── team/                  # 组内技术文档、规范与决策记录
├── third_party/               # 外部依赖与运行库
│   └── toyc/libtoyc.a         # 课程运行时静态库（不入库）
└── build/                     # 本地构建输出目录（不入库）
```

## 当前实现与构建

已实现词法分析、递归下降语法分析与选做语义分析。IR、目标代码生成和优化尚未实现。
前端采用手写实现，无需 Flex、Bison 或 ANTLR。构建需要 C++17 编译器、CMake 3.20 及以上版本，
测试使用 Python 3。

```sh
cmake -S . -B build
cmake --build build -j2
./build/compiler -token < tests/lexical/l01_keywords.c
./build/compiler -ast < tests/syntax/a01_minimal.c
```

源码从 stdin 读取，评测结果写 stdout，额外诊断写 stderr。`-ast` 通过时输出 `accept`，
失败时输出 `reject` 和按升序排列的 0 基错误行号。语义错误退出码为 1；
现有词法、语法 reject 仍返回 0，与课程要求错误时非零退出存在差异。
`-opt` 静默接受；尚未实现的 `-ir`、`-asm` 模式在前端检查通过后返回 4。

## 语义分析

语义接口位于 `src/headers/sema.h`，实现位于 `src/Impls/sema.cpp`，
由 `src/main.cpp` 在词法、语法均通过后调用，与语法分析共用 `-ast`。
检查器不修改 AST，内部维护作用域栈、符号绑定、表达式类型及可选常量值。

已实现的检查包括：

- 同层重复声明、名称使用前声明、名称种类检查、嵌套作用域遮蔽与常量赋值限制。
- 函数按源码顺序登记，支持自身递归，拒绝前向调用；预置 `int getint()` 与 `void putint(int)`。
- 函数实参数量、int/void 使用约束、条件和运算数类型、return 类型，以及 `int main()` 签名。
- 循环外的 break/continue、编译期可确定的除零和取模零。
- 使用结构化控制流出口集合检查函数出口可达性，处理恒定条件、循环跳转和不可达 return。

诊断按行去重；重复声明保留原绑定，无效表达式抑制连锁类型诊断，独立语句继续检查。
常量计算超出 32 位有符号整数范围时停止传播，不据此证明条件恒真或恒假。

## 测试与验证范围

```sh
python3 scripts/test.py -token
python3 scripts/test.py -ast
```

语法与语义用例存放于 `tests/syntax/`，每个 `.c` 配对 `.check-ast`。
新增用例覆盖常量赋值、前向调用、缺少返回、常量除零、不可达返回、函数名遮蔽、
参数重名、void 条件、递归与恒真循环返回。测试日志位于 `tests/*.log`，不纳入版本控制。

本次 macOS ARM64 验证：CMake 构建通过，仓库词法测试 30/30、语法与语义测试 35/35 通过。
外部 `cases20261110/syntax` 中语义用例 5/5 通过；整个 syntax 集合为 24/25。
唯一差异是旧 `s05_while_without_condition.check-ast` 要求同一行报错两次，
而仓库后续修订的基准和 Parser 均只报一次；本次验收忽略该旧基准差异。
AST 测试脚本不检查编译器退出码，语义 reject 的退出码已另行验证。

尚未验证 Linux 构建及代码生成全链路；后者需要完成目标代码生成并配置 RISC-V 工具链、
QEMU 和课程运行库。当前结果不代表 `-asm` 或全阶段回归已通过。

## 调试输出与本地可视化

`-dump-ast` 是调试模式，不参与评测：语法无错时把整棵 AST 缩进打印到 stdout，
每个节点一行，含种类、名称/运算符/常量值与 `@行:列` 位置；Binary 的 `left:`/`right:`、
If 的 `cond:`/`then:`/`else:` 等前缀标明子节点角色，Unit 与 Block 行给出 `end=` 位置：

```sh
./build/compiler -dump-ast < tests/syntax/a05_function_call.c
```

`scripts/visualize.py` 在 localhost:14112 起一个本地页面（亮色主题），左侧编辑源码，
右侧分别展示 stdout 与 stderr，顶部模式条含 `-token`/`-ast`/`-dump-ast`/`-ir`/`-asm`：

```sh
python3 scripts/visualize.py   # 启动前自动 cmake 构建，可用 --no-build 跳过
```

## 参考资料与官方资源

课程官方站点：<https://lightsmilew.github.io/compiler-principles/>

核心文档索引：

| 查阅内容 | 站点路径 | 本地镜像路径 |
|---|---|---|
| 开发环境与工具链配置 | `/docs/guide/environment` | `docs/course/site/guide/environment.md` |
| ToyC 词法与文法规范（语言权威定义） | `/docs/reference/grammar` | `docs/course/site/reference/grammar.md` |
| 统一驱动接口与工作流 | `/docs/guide/workflow` | `docs/course/site/guide/workflow.md` |
| 评分标准与成绩构成 | `/docs/guide/grading` | `docs/course/site/guide/grading.md` |
| 希冀平台提交指南 | `/docs/guide/submission` | `docs/course/site/guide/submission.md` |
| 实验报告撰写规范 | `/docs/guide/report` | `docs/course/site/guide/report.md` |
| 各实验阶段指南正文（1 至 6 阶段） | `/docs/labs/part1-lexer` … | `docs/course/site/labs/` |
| 资源下载（报告模板、库文件） | `/docs/reference/downloads` | `docs/course/attachments/` |

课程原始资料的本地拉取与更新说明见 `docs/course/README.md`。

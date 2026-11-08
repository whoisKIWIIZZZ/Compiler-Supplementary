# ToyC 编译器（Pineapple-Snow-iii）


## how to use CMake
```shell
cmake -S . -B build && make -C build && ./compiler -token < tests/lexical/l01_keywords.c 
```
`tests/lexical/l01_keywords.c `只是一个实例,你可以随意调换.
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

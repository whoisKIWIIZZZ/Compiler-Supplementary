# ToyC Compiler

- Pineapple-Snow-iii
- @[张明宇](https://github.com/zoomy14112),@[易守拙](https://github.com/whoisKIWIIZZZ),@[杨研亮](https://github.com/xhkzdepartedream),@[扶阳](https://github.com/guuu1226)

## 项目概述

本项目为武汉大学计算机学院《编译系统实践》课程实验.目标为实现一个针对 ToyC 语言的编译器,将源程序编译为 RISC-V 64（RV64GC）汇编代码,链接课程静态运行时库 `libtoyc.a`,并在 `qemu-riscv64` 模拟器中执行验证.


| 阶段 | 分支名称 | 阶段目标与交付产出 |
|---|---|---|
| 1. 词法分析 | `part1-lexer` | 扫描源代码字符流,输出标准化 Token 序列 |
| 2. 语法分析 | `part2-parser` | 解析 Token 序列,构建抽象语法树（AST） |
| 选做. 语义分析 | `part2-semantic` | 作用域检查、类型检查与控制流验证（与语法分析共用接口与提交） |
| 3. 中间代码生成 | `part3-ir` | 遍历 AST 生成中间表示（IR）,维护符号表与作用域栈 |
| 4. 目标代码生成 | `part4-codegen` | 将 IR 转换为 RV64GC 汇编,处理指令选择、栈帧布局与寄存器分配 |
| 5. 中间代码优化 | `part5-ir-optimization` | 数据流分析与 IR 级代码优化（传入 `-opt` 参数时启用） |
| 6. 目标代码优化 | `part6-target-optimization` | 汇编级窥孔优化与指令调整（传入 `-opt` 参数时启用） |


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

## Build

```sh
cmake -S . -B build
cmake --build build -j2
./build/compiler -token < tests/lexical/l01_keywords.c
./build/compiler -ast < tests/syntax/a01_minimal.c
```
## Testcases

```sh
python3 scripts/test.py -[token|ast|ir|asm]
```
Check `tests/*.log` for logs.

## Visualize offline
We support `-dump-ast` and `visualize.py` in browser.

`-dump-ast`  prints the whole AST in stdout.
每个节点一行,含种类、名称/运算符/常量值与 `@行:列` 位置；Binary 的 `left:`/`right:`、
If 的 `cond:`/`then:`/`else:` 等前缀标明子节点角色,Unit 与 Block 行给出 `end=` 位置:

```sh
./build/compiler -dump-ast < tests/syntax/a05_function_call.c
```

`scripts/visualize.py` 在 localhost:14112 起一个本地页面,左侧编辑源码,
右侧分别展示 stdout 与 stderr,顶部模式条含 `-token`/`-ast`/`-dump-ast`/`-ir`/`-asm`:

```sh
python3 scripts/visualize.py   
```

## 参考资料与官方资源

<https://lightsmilew.github.io/compiler-principles/>. We save the markdown version in `./docs`.

More see  `docs/course/README.md`.

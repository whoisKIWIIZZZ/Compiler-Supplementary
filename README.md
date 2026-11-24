# ToyC Compiler
本项目为武汉大学计算机学院《编译系统实践》课程实验.目标为实现一个针对 ToyC 语言的编译器,将源程序编译为 RISC-V 64（RV64GC）汇编代码,链接课程静态运行时库 `libtoyc.a`,并在 `qemu-riscv64` 模拟器中执行验证.

- 队伍名:Pineapple-Snow-iii
- 组员:
    - @[张明宇](https://github.com/zoomy14112),
    - @[易守拙](https://github.com/whoisKIWIIZZZ),
    - @[杨研亮](https://github.com/xhkzdepartedream),
    - @[扶阳](https://github.com/guuu1226)


| 阶段 | `main.cpp`里的目标名称 | 阶段目标与交付产出 |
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
|──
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
├── third_party/               # 外部静态库 （libtoyc.a）
├── slides/                    # 答辩 ppt
├── report/                    # 报告
├── assets/                    # 运行截图
└── docs/                      # 文档目录
   ├── course/                 # 课程官方资料与站点镜像
   └── team/                   # 组内技术文档、规范与决策记录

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

macOS 没有 `qemu-riscv64` 时, 可以借 Docker Desktop 跑 `-asm` 用例 (需要 `riscv64-unknown-elf-gcc`, 说明见脚本开头):

```sh
python3 scripts/test.py -asm --qemu scripts/qemu-riscv64-docker.sh
```

`-asm` 会用同一个 RISC-V GCC 以 `-O2` 编译每个性能用例作为基准, 按课程规则 (各用例加速比的几何平均 S) 给出性能分档:
stdout 末尾打印一行 `[PERF]` 结论, 逐例耗时写在 `tests/codegen.log`. 加 `--no-perf-score` 可跳过.
本地计时已扣除模拟器启动开销, 但与官方环境不同, 只能作为参考.

## 中间代码优化

`-opt` 启用第五部分的 IR 优化管线, 源文件依次经过:

| 顺序 | pass | 作用 |
|---|---|---|
| 1 | `mem2reg` | 支配树 + 迭代支配边界插 phi, 栈式重命名, 把局部变量和形参提升成 SSA 值 |
| 2 | 尾递归转循环 | `return f(...)` 改成跳回入口, 参数由入口 phi 同时更新 |
| 3 | 函数内联 | 按调用图迭代展开非递归小函数, 实参替换形参, 多返回点在 continuation 用 phi 合并 |
| 4 | 常量折叠 / 代数化简 | 按 32 位补码语义求值, 传播常量, 化简 `x+0`, `x*1`, `x-x` 等恒等式 |
| 5 | 控制流简化 | 折叠恒真分支, 删除不可达块, 合并单前驱块, 退化 phi |
| 6 | CSE | 沿支配树维护作用域表达式表, 复用支配当前点的相同计算 |
| 7 | DCE | 从 store / call / 终结指令反向标记, 删除无名结果且无副作用的指令; 无副作用、无外部使用者的循环整体删除 |
| 8 | LICM | 补预头, 把循环内操作数都在循环外的纯计算移到预头 |
| 9 | 循环版本化 | 条件在循环外确定时复制循环, 把条件替换成两版常量并折叠 |
| 10 | 强度削减 | 派生归纳变量替代 `i*k`; 2 的幂 / `2^k±1` 乘法换移位; 有符号常量除模换魔数乘 + 修正 |

先做一次 mem2reg, 再迭代 `常量折叠 → CFG 简化 → CSE → DCE → LICM → 版本化 → 强度削减`
直到不动点. 魔数除法需要 2×32→64 位乘积, IR 里用 `sext` / `mul i64` / `lshr` /
`trunc` 表示; 后端的 SpillAll 为 i64 虚拟寄存器单独使用 8 字节栈槽和 `ld` / `sd`.

```sh
./build/compiler -ir  < input.c > before.ll
./build/compiler -ir -opt < input.c > after.ll
./build/compiler -asm -opt < input.c > input.s
```

## Visualize offline
We support`visualize.py` in browser, and the page prints the whole AST in stdout.
```sh
python3 scripts/visualize.py
```
每个节点一行,含种类、名称/运算符/常量值与 `@行:列` 位置；Binary 的 `left:`/`right:`、If 的 `cond:`/`then:`/`else:` 等前缀标明子节点角色,Unit 与 Block 行给出 `end=` 位置:

## 阶段展示
### slides
[here](./slides/pre1/pre1.pdf)

### Visualization Results
#### 词法分析演示结果
![词法分析演示结果](./assets/image-1.png)
#### 正确的语法分析演示结果
![正确的语法分析演示结果](./assets/image-2.png)
#### 语法树演示结果
![语法树演示结果](./assets/image-3.png)
#### 错误的语法分析演示结果
![错误的语法分析演示结果](./assets/image-4.png)

## Acknowledgement

<https://lightsmilew.github.io/compiler-principles/>. We save the markdown version in `./docs`.

More see  `docs/course/README.md`.

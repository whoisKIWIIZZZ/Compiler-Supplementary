# ToyTensor

ToyTensor 是一门描述神经网络的小语言。它的编译器从入口文件加载模块，在运行前检查张量形状、切片边界和下标值域，再生成 PyTorch 代码执行。本仓库是《编译原理》研究型项目“编译原理、方法和技术在深度学习领域的应用”的实现。

**[观看演示视频（4 分 58 秒）](video/renders/ToyTensor-Qwen3.mp4)** · [视频章节与字幕](video/README.md) · [研究报告（PDF）](main.pdf)

视频从下面这处漏写的转置讲起，展示编译器如何找出反例、优化矩阵乘法，最后用 ToyTensor 复现神经元胞自动机的图像生长与 PBR 纹理合成。想直接看变色龙从单个细胞长成图像，可以跳到 **03:57**。

```c
Tensor[B, T, T] score(Tensor[B, T, D] q, Tensor[B, T, D] k) {
    return softmax(q @ k, 2);   // 忘了转置 k
}
```

```text
error: 矩阵乘 @ 的内维不相等: 左 [B, T, D], 右 [B, T, D], 需要 D == T, 反例: D=3, T=2
```

`T` 与 `D` 恰好相等时，这个错误在 PyTorch 里不会报错，只会算出错误的结果。

## 构建与运行

需要 CMake、支持 C++17 的编译器和装有 PyTorch 的 Python。

```sh
cmake -S . -B build && cmake --build build -j8
uv venv --python 3.12 .venv && uv pip install --python .venv/bin/python torch numpy

python3 scripts/run.py examples/mnist_mlp.tt                     # 编译并训练
python3 scripts/run.py examples/mnist_vit.tt -- --device mps     # 用 Mac 的 GPU
python3 scripts/run.py examples/mnist_mlp.tt -- --data random    # 不下载数据
```

第一次运行会把 MNIST 下载到 `data/`（约 11 MB）。

单独使用编译器：

```sh
./build/ttc -ast file.tt          # 只检查, 输出 accept 或 reject
./build/ttc -token file.tt        # Token 序列
./build/ttc -dump-ast file.tt     # 语法树
./build/ttc -ir [-opt] file.tt    # 带形状的 SSA, 加 -opt 时附优化统计
./build/ttc -shape file.tt        # 每个变量推导出的形状
./build/ttc -py [-opt] file.tt    # 生成 PyTorch 代码
```

## 多文件编译与越界检查

从入口文件开始编译，不需要列出依赖文件。下面这个例子把分类器、配置、损失函数和训练入口拆到了四个文件里：

```sh
./build/ttc -deps examples/modules/train.tt
python3 scripts/run.py examples/modules/train.tt -- --data random
```

[入口](examples/modules/train.tt) 用 `import "layers/linear.tt" as nn;` 引入模块，再用 `nn::Linear classifier(784, cfg::CLASSES);` 创建实例。也可以用 `from "metrics.tt" import loss;` 直接引入公开的名字。路径相对于写下导入语句的文件。

对比两种表长下的同一次查表操作，并检查循环的最后一次切片：

```sh
./build/ttc -analyze examples/bounds/check.tt
./build/ttc -range examples/bounds/check.tt
```

[检查示例](examples/bounds/check.tt) 刻意保留两处风险，预期 `SAFE=1 MAY_FAIL=2 UNSAFE=0`。将 `i <= N` 改成 `i < N`，再把第二张表的行数从 5 改为 10，三个检查都能通过。分析只需要 C++ 编译器，不需要 PyTorch。

- `-analyze` 列出切片、查表和分类标签检查；`-range` 还显示每个调用上下文的整数和 Index 元素闭区间。统计按静态调用路径计数，不是运行次数。
- 常规编译也执行这些检查。部分取值可能违规或无法证明时给出警告；加 `-Werror` 后警告也会使编译失败。确定违规时直接拒绝。
- `-dynamic` 保留动态检查，跳过静态形状和值域诊断，不能与 `-range` 或 `-analyze` 同用。

## 示例程序

| 文件 | 内容 | 测试集正确率 |
|---|---|---|
| `examples/mnist_mlp.tt` | 两层全连接网络，2000 步 | 96.5% |
| `examples/mnist_vit.tt` | 3 层视觉 Transformer，3000 步 | 96.3% |
| `examples/mnist_resnet.tt` | 带残差连接的卷积网络，2 轮 | 98.8% |
| `examples/lowrank.tt` | 低秩适配层，展示矩阵链重排 | — |

正确率是随机种子 0 下单次运行的结果。`mnist_mlp` 用 CPU，另外两个用 MPS。

## 较大的项目

[projects/Cells2Pixels](projects/Cells2Pixels/README.md) 用多个 `.tt` 文件复刻了论文 *Neural Cellular Automata: From Cells to Pixels* 的两个二维任务，训练一步的损失和梯度与原仓库逐项对照过。

## 编译流程

| 阶段 | 源文件 | 方法 |
|---|---|---|
| 词法分析 | `lexer.cpp` | 手写 DFA，最长匹配 |
| 语法分析 | `parser.cpp` | 递归下降，恐慌模式恢复 |
| 模块加载与名字绑定 | `modules.cpp` | 规范路径去重、DFS 检环、可见性检查和全局符号重命名 |
| 语义分析 | `sema.cpp` | 作用域栈、类型检查、返回路径、副作用传播 |
| IR 生成 | `irgen.cpp`、`mem2reg.cpp` | 先 alloca 形式，再按支配边界转成剪枝 SSA |
| 形状分析 | `shape_rules.cpp`、`poly.cpp` | 前向数据流不动点，维度是符号多项式 |
| 值域分析 | `ranges.cpp` | CFG 边上的区间、循环拓宽、调用上下文摘要 |
| 优化 | `algebra.cpp`、`cse.cpp`、`dce.cpp` | 常量折叠、恒等式、矩阵链动态规划、CSE、DCE |
| 代码生成 | `pygen.cpp` | 消去 phi，按 merge / follow 标记还原 if 与 while |
| 运行时 | `runtime/toytensor_rt.py` | 权重初始化、优化器、形状检查、MNIST 读取 |

语言定义见 [docs/ToyTensor语言说明.md](docs/ToyTensor语言说明.md)，设计理由与局限见 [docs/设计说明.md](docs/设计说明.md)。

## 测试与实验

```sh
python3 scripts/test.py                        # 回归测试
.venv/bin/python scripts/fuzz.py 5000 2026     # 静态分析与 PyTorch 的对照实验
.venv/bin/python scripts/fuzz_flow.py 2000 1      # 控制流还原与 Python 的对照实验
.venv/bin/python scripts/bench.py              # 优化前后的耗时
```

`tests/` 每类用例里，`a` 开头应被接受，`r` 开头应被拒绝，`w` 开头应给出警告，`x` 开头会实际运行。

## 来源

本仓库由《编译系统实践》小组项目 Compiler-Practice 的提交 `cf27f10` 派生。

- 沿用后扩展：词法分析器、语法分析器骨架、支配树与 mem2reg、SSA 的 use-def 维护。
- 重新编写：语义分析、IR 定义、IR 生成、符号多项式、形状分析、各优化 pass、Python 代码生成、运行时、全部测试与实验脚本。
- 删除：RISC-V 后端及只服务于 ToyC 的优化。

初版新编写的部分由 AI（Claude）生成；后续模块系统与值域分析扩展由 Codex 实现；Cells2Pixels 项目及其需要的内建函数由 Claude 编写。没有使用 ANTLR、Flex、Bison 等工具。

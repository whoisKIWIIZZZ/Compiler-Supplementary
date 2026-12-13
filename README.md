# ToyTensor

ToyTensor 是一门描述神经网络的小语言。它的编译器在运行之前检查张量形状，证明不了的地方插入运行时检查，再生成 PyTorch 代码执行。本仓库是《编译原理》研究型项目“编译原理、方法和技术在深度学习领域的应用”的实现。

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

## 示例程序

| 文件 | 内容 | 测试集正确率 |
|---|---|---|
| `examples/mnist_mlp.tt` | 两层全连接网络，2000 步 | 96.5% |
| `examples/mnist_vit.tt` | 3 层视觉 Transformer，3000 步 | 96.3% |
| `examples/mnist_resnet.tt` | 带残差连接的卷积网络，2 轮 | 98.8% |
| `examples/lowrank.tt` | 低秩适配层，展示矩阵链重排 | — |

正确率是随机种子 0 下单次运行的结果。`mnist_mlp` 用 CPU，另外两个用 MPS。

## 编译流程

| 阶段 | 源文件 | 方法 |
|---|---|---|
| 词法分析 | `lexer.cpp` | 手写 DFA，最长匹配 |
| 语法分析 | `parser.cpp` | 递归下降，恐慌模式恢复 |
| 语义分析 | `sema.cpp` | 作用域栈、类型检查、返回路径、副作用传播 |
| IR 生成 | `irgen.cpp`、`mem2reg.cpp` | 先 alloca 形式，再按支配边界转成剪枝 SSA |
| 形状分析 | `shape_rules.cpp`、`poly.cpp` | 前向数据流不动点，维度是符号多项式 |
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

新编写的部分由 AI（Claude）生成。没有使用 ANTLR、Flex、Bison 等工具。

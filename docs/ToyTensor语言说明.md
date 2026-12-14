# ToyTensor 语言说明

本文档定义 ToyTensor 的词法、文法、类型与形状规则，供编写程序和核对编译器行为使用。

## 1. 词法

| 类别 | 正则 | 例子 |
|---|---|---|
| 标识符 | `[A-Za-z_][A-Za-z0-9_]*` | `x`、`fc1` |
| 整数 | `[0-9]+`，不超过 2147483647 | `28` |
| 浮点数 | `[0-9]+(\.[0-9]+)?([eE][+-]?[0-9]+)?`，小数与指数至少有一个 | `0.1`、`1e-3` |
| 字符串 | `"[^"\n]*"`，用于导入路径或 `print` | `"loss"` |
| 类型关键字 | | `int float void Tensor Index dim` |
| 声明关键字 | | `const layer param` |
| 控制关键字 | | `if else while break continue return` |
| 运算符 | | `+ - * / % @ = == != < > <= >= && \|\| ! ?` |
| 界符 | | `( ) { } [ ] ; , ::` |

空白、`//` 行注释和 `/* */` 块注释被跳过。识别采用最长匹配：`a>=b` 得到一个 `>=`，`a> =b` 得到 `>` 和 `=`；`1e` 读不到指数数字，退回到最后的接受位置，得到整数 `1` 和标识符 `e`。

## 2. 文法

```ebnf
Unit      = { Import | [ "pub" ] ( Const | Layer | Instance | Func ) } ;
Import    = "import" STRING "as" ID ";" | "from" STRING "import" ID { "," ID } ";" ;
Ref       = ID [ "::" ID ] ;
Const     = "const" ("int" | "float") ID "=" Expr ";" ;
Layer     = "layer" ID "(" [ "dim" ID { "," "dim" ID } ] ")" "{" { Member } "}" ;
Member    = "param" Type ID [ "=" ID [ "(" Expr ")" ] ] ";" | Instance | Func ;
Instance  = Ref ID "(" [ Expr { "," Expr } ] ")" ";" ;
Func      = Type ID "(" [ Param { "," Param } ] ")" Block ;
Param     = ( Type | "dim" ) ID ;
Type      = "void" | "int" | "float" | ( "Tensor" | "Index" ) [ Shape ] ;
Shape     = "[" [ Dim { "," Dim } ] "]" ;
Dim       = "?" | Expr ;

Block     = "{" { Stmt } "}" ;
Stmt      = Block | ";" | Expr ";" | ID "=" Expr ";"
          | [ "const" ] Type ID "=" Expr ";"
          | "if" "(" Expr ")" Stmt [ "else" Stmt ]
          | "while" "(" Expr ")" Stmt
          | "break" ";" | "continue" ";" | "return" [ Expr ] ";" ;

Expr      = And { "||" And } ;
And       = Rel { "&&" Rel } ;
Rel       = Add { ( "<" | ">" | "<=" | ">=" | "==" | "!=" ) Add } ;
Add       = Mul { ( "+" | "-" ) Mul } ;
Mul       = Unary { ( "*" | "/" | "%" | "@" ) Unary } ;
Unary     = ( "+" | "-" | "!" ) Unary | Primary ;
Primary   = INT | FLOAT | STRING | Ref | Ref "(" [ Expr { "," Expr } ] ")"
          | "(" Expr ")" | "[" [ Expr { "," Expr } ] "]" ;
```

- 左递归已改写成循环，同层运算符左结合。`@` 与 `*` 同级，和 Python 一致。
- `ID` 开头的 `Primary` 有左公因子，读完 `ID` 后看是否有左括号。
- 语句以 `ID` 开头时要多看一个 Token，区分赋值与表达式语句。其余位置都是 LL(1)。
- `else` 归属最近的 `if`。

### 文件与模块

- 命令行传入的文件是根模块。每个导入路径相对于所在文件解析；从标准输入编译时，根模块的导入相对于当前目录。只加载可达文件，按规范路径去重，禁止模块依赖成环。
- 顶层常量、函数、层或实例前加 `pub` 才能被其他模块导入。导入名不自动转为导出名。每个文件独立解析名字，模块别名、选择性导入名和当前模块全局名不能重名。
- `import "lib.tt" as lib;` 后用 `lib::name`。也可以写 `from "lib.tt" import A, B;`，直接使用 `A`、`B`。模块语法中的关键字按上下文识别。
- 同一文件内的函数可以互相调用。常量和层定义仍须遵循原有声明顺序。依赖模块先于引用方初始化，共享依赖只初始化一次。

## 3. 类型

| 类型 | 含义 |
|---|---|
| `int`、`float` | 标量。`int` 可以隐式转成 `float`，反过来不行 |
| `Tensor[...]` | 浮点张量，`Tensor[]` 是 0 维 |
| `Index[...]` | 整数下标张量，如标签。不能参与算术运算 |
| `dim` | 只用于形参，表示编译期维度，函数体里当 `int` 用 |

- 不写形状的 `Tensor x = ...` 由编译器推导。写了形状就是标注，对变量的每一次赋值都有效。
- 整数 `/` 与 `%` 向下取整，与 Python 相同：`-7 / 2` 等于 `-4`。
- 比较与逻辑运算的结果是 `int` 的 0 或 1，`&&` 与 `||` 短路求值。
- 变量声明必须带初值。维度变量、全局常量和函数名不能被遮蔽。

## 4. 维度变量

函数签名里第一次出现的名字是隐式维度变量，调用时由实参反推：

```c
Tensor[N, O] f(Tensor[N, I] x, Tensor[I, O] w) { return x @ w; }
```

- 维度变量表示任意正整数。函数体必须对所有取值都成立，所以 `N` 与 `M` 不会被当成相等。
- 每个隐式维度必须单独占据某个形参的某一维。`H * D` 无法拆开，要写成显式参数：`f(dim H, dim D, Tensor[B, H * D] x)`。
- `?` 表示静态未知的一维。

## 5. 层与训练

```c
layer Linear(dim I, dim O) {
    param Tensor[I, O] w;             // 二维及以上默认 kaiming 初始化
    param Tensor[O] b;                // 一维默认 zeros
    Tensor[N, O] forward(Tensor[N, I] x) { return x @ w + b; }
}
Linear fc(784, 10);                   // 顶层实例, fc(x) 就是调用 forward
```

- 初始化方式可以写成 `= zeros`、`= ones`、`= normal`、`= kaiming`。
- `= normal(s)` 指定标准差，`= uniform(s)` 在 `[-s, s)` 上均匀取值。`s` 在建层时求值，只能用数字、层的维度、全局常量、四则运算和 `sqrt`，例如 `uniform(sqrt(6.0 / I) / 10.0)`。
- 层里可以包含其他层的实例，只能引用前面已经定义的层。
- `sgd(loss, lr)` 与 `adam(loss, lr)` 做一次反向传播并更新全部顶层实例的权重。`forward` 不能直接或间接调用它们。
- 程序从 `void main()` 开始。只有根模块可定义入口函数。没有入口的文件可以检查和生成库代码，但不能用 `scripts/run.py` 运行。

## 6. 内建函数与形状规则

| 函数 | 输入 → 输出 |
|---|---|
| `a @ b` | `[..., n, k] @ [..., k, m]` → `[..., n, m]`，批维度按广播合并 |
| `+ - * /` | NumPy 广播：从末维对齐，相等或有一边为 1 |
| `relu gelu tanh sigmoid exp log sqrt` | 形状不变，`exp log sqrt` 也接受标量 |
| `layer_norm(x)` | 沿最后一维归一化，不含可学习参数 |
| `sin cos abs` | 形状不变 |
| `positive(x)` | 形状不变，大于 0 处为 1，其余为 0，没有梯度 |
| `detach(x)` | 形状不变，截断梯度 |
| `unit_grad(x)` | 形状不变，反向时把流回 `x` 的总梯度缩放到单位长度 |
| `softmax(x, axis)` | 形状不变 |
| `argsort(x, axis)` | 形状不变，得到从小到大排序的 `Index`。`argsort(rand([n]), 0)` 是随机排列 |
| `max(x, axis)` | 去掉该轴 |
| `sum(x) mean(x)` | → `[]` |
| `sum(x, axis) mean(x, axis) argmax(x, axis)` | 去掉该轴，`argmax` 得到 `Index` |
| `transpose(x, a, b)` | 交换两个轴 |
| `reshape(x, [...])` | 元素总数不变，最多一个 `-1` |
| `flatten(x, axis)` | 从 `axis` 起合并成一维 |
| `concat(a, b, axis)` | 该轴相加，其余相等 |
| `slice(x, axis, start, end)` | 该轴变成 `end - start` |
| `size(x, axis)` | → `int`，保留符号值 |
| `conv2d(x, w, stride, pad)` | `[N,C,H,W]`、`[O,C,K1,K2]` → `[N,O,H',W']` |
| `max_pool2d avg_pool2d(x, k, stride)` | `[N,C,H,W]` → `[N,C,H',W']` |
| `embedding(table, index)` | `[V,D]`、`[...]` → `[...,D]` |
| `take_rows(x, index)` | `[B,V,D]`、`[B,S]` → `[B,S,D]`，每个批次各取自己的行 |
| `replace_rows(table, index, rows)` | `[V,...]`、`[N]`、`[N,...]` → `[V,...]`，返回新表，原表不变 |
| `resize(x, h, w)` | `[N,C,H,W]` → `[N,C,h,w]`，双线性插值 |
| `cross_entropy(scores, labels)` | `[N,C]`、`[N]` → `[]` |
| `equal(a, b)` | 两个 `Index` 逐元素比较，得到 0 / 1 的 `Tensor` |
| `item(x)` | 0 维张量 → `float` |
| `zeros ones randn rand([...])` | 创建张量，`rand` 在 `[0, 1)` 上均匀取值 |
| `arange(n)` | → `[n]`，内容是 0 到 n-1 |
| `randint(low, high)` | → `int`，取值 `[low, high)` |
| `load("name", [...])` | 读数据目录下的 `name.pt`，运行时核对形状 |
| `save("name", x)` | 把张量写到 `name.pt` |
| `save_weights("name") load_weights("name")` | 存取全部顶层实例的权重 |
| `adam_reset()` | 清空 `adam` 的动量 |
| `train_images test_images(start, n)` | → `[n, 1, 28, 28]` |
| `train_labels test_labels(start, n)` | → `Index[n]` |
| `print(...)` | 输出任意个值 |

窗口输出尺寸 `H' = floor((H + 2 * pad - K) / stride) + 1`。轴必须是编译期常量，负数从末尾数。

### 下标与切片边界

`slice(x, axis, start, end)` 取半开区间，要求 `0 <= start < end <= size(x, axis)`。`embedding`、`take_rows` 和 `replace_rows` 的下标必须在 `[0, V)`，`cross_entropy` 的标签必须在 `[0, C)`。编译器显示的值域是**闭区间**，例如 MNIST 标签为 `[0, 9]`，`argmax(x, axis)` 的结果为 `[0, size(x, axis)-1]`。值域中的 `?` 表示该端点未知。

区间完全合法时记为 SAFE；确定违反边界时记为 UNSAFE 并拒绝；其他情况记为 MAY_FAIL，发出警告，运行时仍由切片函数或 PyTorch 检查。

## 7. 正例与反例

| 程序片段 | 结论 |
|---|---|
| `Tensor[B, H * D] f(dim H, dim D, Tensor[B, D * H] x) { return x; }` | 接受，乘法可交换 |
| `Tensor[N, 64, 14, 14] y = max_pool2d(x, 2, 2);`，`x` 是 `[N, 64, 28, 28]` | 接受 |
| `Tensor[N] f(Tensor[N] a, Tensor[M] b) { return a + b; }` | 拒绝，反例 `M=3, N=2` |
| `reshape(x, [B, 100])`，`x` 是 `[B, 3, 32]` | 拒绝，`96*B != 100*B` |
| `Tensor[B, H, D] f(Tensor[B, H * D] x) {...}` | 拒绝，`H` 无法反推 |
| `int a;` | 拒绝，缺少初值 |
| `x @ w`，`x` 是 `[B, ?]`，`w` 是 `[8, 4]` | 接受并警告，运行时检查 |

完整用例见 `tests/`。

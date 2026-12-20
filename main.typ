// 编译：typst compile main.typ
#import "prem.typ": *
#import "@preview/fletcher:0.5.8" as fletcher: diagram, edge, node

#let report-title = [编译原理、方法和技术在深度学习领域的应用]
#let report-subtitle = [——以张量语言 ToyTensor 的形状检查与代码生成为例]

#show: conf
#set document(title: "编译原理、方法和技术在深度学习领域的应用")

// 代码：行内与块都用等宽字体, 中文退回正文字体
#show raw: set text(font: ("Latin Modern Mono", cjk))
#show raw.where(block: false): set text(size: 1.088em)
#show raw.where(block: true): set text(size: 0.92em)
#show raw.where(block: true): it => block(
  width: 100%,
  inset: (x: 0.9em, y: 0.7em),
  radius: 3pt,
  fill: luma(247),
  breakable: true,
)[
  #set par(leading: 0.6em, justify: false, first-line-indent: 0pt)
  #it
]
#show figure: set block(above: 1.2em, below: 1.2em)
#show figure.where(kind: table): set figure.caption(position: top)
#show figure.where(kind: table): set block(breakable: true)
#show figure.caption: set text(size: 0.92em)
#show link: set text(fill: accent)

// 三线表：第一行是表头
#let tri(columns, align: left, caption: none, ..cells) = figure(
  caption: caption,
  kind: table,
  {
    set text(size: 9.2pt)
    set par(leading: 0.6em, justify: false, first-line-indent: 0pt)
    let cells = cells.pos()
    let n = if type(columns) == int { columns } else { columns.len() }
    table(
      columns: columns,
      align: align,
      stroke: none,
      inset: (x: 5pt, y: 4.5pt),
      table.hline(stroke: 0.8pt),
      table.header(..cells.slice(0, n).map(strong)),
      table.hline(stroke: 0.5pt),
      ..cells.slice(n),
      table.hline(stroke: 0.8pt),
    )
  },
)
#show "）": ")"
#show "：": ":"
#show "。": "."
#show "（": "("
#show "，": ","
#show "；": ";"
#cover(
  title: report-title,
  subtitle: report-subtitle,
  // TODO: 填写姓名与学号
  author: [易守拙 2024300001103 \ 杨研亮 2024302183034],
)

#abstract-block[
  深度学习程序里最常见的一类错误是张量形状不匹配。Python是动态类型语言,PyTorch 要到运行时才报错，维度碰巧相等时还会给出错误结果而不报错。本报告把编译技术用于这个问题：设计张量语言 ToyTensor，并用 C++ 实现它的编译器，包括手写 DFA 词法分析、递归下降语法分析、符号表与类型检查、SSA 中间表示、优化和 PyTorch 代码生成。核心是以整系数多项式为抽象值的形状分析，以及检查下标越界的区间分析。在 5000 个随机变异程序上，编译器判定无误的 982 个全部能运行；示例网络在 MNIST 上的正确率最高为 98.8%；矩阵链重排使低秩适配层提速 3.2 倍。我们还用约 700 行 ToyTensor 复刻了 SIGGRAPH 论文 Cells2Pixels 的两个任务，单步梯度与原实现的相对误差不超过 $5 times 10^(-5)$。

]

#[
  #set text(size: 9.2pt)
  #set par(leading: 0.62em, spacing: 0.62em)
  #set outline.entry(fill: repeat(text(fill: luma(170))[.], gap: 0.25em))
  #show heading: set text(size: 11pt)
  #block(above: 1.6em, below: 0.8em, text(font: heading-font, size: 12pt, weight: "bold")[目录])
  #columns(2, gutter: 2em, outline(title: none, depth: 2, indent: 1.2em))
]
#pagebreak()

= 应用领域及存在的问题

== 所选领域的应用问题与现状

神经网络程序的主要数据是多维数组，即张量。每个算子对操作数的形状都有要求：矩阵乘要求内维相等，卷积要求通道数一致，残差连接要求两边形状相同。一个中等规模的网络有上百次这样的约束，它们分散在不同的函数和文件里。

Zhang 等人 @zhang2018 收集并分析了 175 个 TensorFlow 程序缺陷，形状相关的错误是其中专门讨论的一类。这类错误在 PyTorch 里有两种表现.其一是运行到才报错。错误可能藏在评测分支或最后一个批次里，训练几小时后才触发。其二是不报错，但结果是错的。维度碰巧相等，或者广播规则恰好允许时，程序会照常运行。

下面的函数是一个例子.计算注意力分数，作者忘了转置 `k`：

```c
Tensor[B, T, T] score(Tensor[B, T, D] q, Tensor[B, T, D] k) {
    return softmax(q @ k, 2);   // 应为 q @ transpose(k, 1, 2)
}
```

序列长度 `T` 与特征宽度 `D` 都取 16 时，`q @ k` 是合法的矩阵乘，PyTorch 不会有任何提示，但算出来的已经不是注意力。

现有的处理办法大致有三类。一是在代码里手写断言或用运行时类型标注，问题仍然要到运行时才暴露。二是直接分析 Python 源码，例如 Pythia @lagouvardos2020 跟踪 TensorFlow 程序里的张量形状；难点在于 Python 本身高度动态，分析要处理大量与形状无关的语言特性。三是把形状放进类型系统，例如 Hattori 等人 @hattori2023 的渐进式形状检查，静态证明不了的部分留给运行时。

== 为什么该问题适合用编译技术解决

形状错误符合编译技术擅长处理的问题的几个特征。

+ *性质由程序文本决定。* 每个算子的输出形状是输入形状的函数，不依赖张量里的数值，因此可以沿程序逐条指令推导。这正是数据流分析的形式。
+ *约束是规则化的。* 维度之间几乎只有加法和乘法，可以用多项式表示，并且有可判定的相等关系。
+ *检查信息能直接用于优化。* 一旦知道每个中间结果的形状，就能计算每种求值顺序的代价，从而选出便宜的一种。普通的 Python 解释器没有这个信息。
+ *目标代码可以复用现有框架。* 编译器只需负责检查与变换，自动求导和 GPU 执行交给 PyTorch。

== 本报告聚焦的具体研究问题

+ *正确性：* 能否在不指定具体维度取值的情况下，静态证明一个网络对任意批大小、序列长度都没有形状错误和下标越界？证明不了时，能否给出反例或明确说明“无法判断”？
+ *优化：* 静态形状信息能否用来做普通标量编译器做不到的优化，效果如何？
+ *实用性：* 这样一门小语言能否写出真实规模的训练程序，并且与原来的 PyTorch 实现数值一致？

= 源语言设计

== 文法

ToyTensor 是类 C 语法的静态类型语言。文法产生式如下.花括号表示重复零次或多次，方括号表示可选。

```ebnf
Unit      = { Import | [ "pub" ] ( Const | Layer | Instance | Func ) } ;
Import    = "import" STRING "as" ID ";"
          | "from" STRING "import" ID { "," ID } ";" ;
Ref       = ID [ "::" ID ] ;
Const     = "const" ( "int" | "float" ) ID "=" Expr ";" ;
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

下面这段程序定义了一个全连接层，并创建它的实例：

```c
layer Linear(dim I, dim O) {
    param Tensor[I, O] w;                  // 可训练权重
    param Tensor[O] b;
    Tensor[N, O] forward(Tensor[N, I] x) { return x @ w + b; }
}
Linear fc(784, 10);                        // fc(x) 就是调用 forward
```

== 设计理由与权衡

#tri(
  (1fr, 1.5fr, 1.5fr),
  caption: [主要语法设计与领域需求的对应],
  [设计],
  [对应的需求],
  [代价],
  [形状是类型的一部分：`Tensor[B, T, D]`],
  [接口的形状约定写在签名里，编译器逐个函数检查],
  [函数签名比 Python 长],

  [未声明的名字（如 `B`）自动成为维度变量，表示任意正整数],
  [批大小、序列长度在编写时未知，程序必须对所有取值成立],
  [每个隐式维度必须单独占一维；`H * D` 这样的乘积要写成 `dim` 形参],

  [`?` 表示静态未知的维度],
  [允许真正依赖数据的形状，把检查留到运行时],
  [经过 `?` 的约束只能得到警告],

  [局部变量的形状可以不写],
  [网络内部中间结果很多，逐个标注太繁琐],
  [编译器必须做推导，不能只做核对],

  [`@` 作为矩阵乘运算符，与 `*` 同级],
  [与 Python 习惯一致，便于对照],
  [需要在语义分析中单独处理],

  [`layer`、`param` 是关键字],
  [权重的创建、登记与更新由编译器负责],
  [语言与“训练网络”这个用途绑定],

  [变量必须带初值],
  [后续分析不必处理未初始化的读],
  [略微不便],
)

最重要的取舍是*自己设计语言，而不是分析 Python*。直接分析 PyTorch 源码可以检查已有项目，但大部分精力会花在 Python 的动态特性上，词法与语法分析也只能借用现成的解析器。自定义语言放弃了对已有代码的兼容，换来可控的语义，以及一套完整的、每个阶段都有实际内容的编译流程。

= 词法分析

== Token 类别

#tri(
  (auto, 1.5fr, 1.2fr),
  caption: [Token 类别与正则式],
  [类别],
  [正则式或成员],
  [例子],
  [标识符],
  [`[A-Za-z_][A-Za-z0-9_]*`],
  [`x`、`fc1`],
  [整数],
  [`[0-9]+`，不超过 2147483647],
  [`28`],
  [浮点数],
  [`[0-9]+(\.[0-9]+)?([eE][+-]?[0-9]+)?`，小数与指数至少有一个],
  [`0.1`、`1e-3`],
  [字符串],
  [`"[^"\n]*"`],
  [`"loss"`],
  [类型关键字],
  [`int float void Tensor Index dim`],
  [],
  [声明关键字],
  [`const layer param`],
  [],
  [控制关键字],
  [`if else while break continue return`],
  [],
  [运算符],
  [`+ - * / % @ = == != < > <= >= && || ! ?`],
  [`>=`],
  [界符],
  [`( ) { } [ ] ; , ::`],
  [`::`],
)

关键字与标识符的正则式相同，先按标识符识别，再查关键字表。`import`、`from`、`as` 和 `pub` 是*上下文关键字*，词法上仍是标识符，由语法分析器根据位置判断，所以已有程序里叫 `from` 的变量不受影响。

== 与 DFA 的对应关系

词法分析器与课上ToyC语言几乎一致,同样采用是手写，没有使用 Flex。标识符、数字与字符串各自对应一段循环，运算符和界符用一个 28 个状态的 DFA 识别：转移函数是 `step_dfa_transition`，接受状态由数组 `dfa_accepting_kinds`函数给出。@fig-dfa 画出其中与 `=`、`>`、`&` 有关的部分。

#figure(
  diagram(
    node-stroke: 0.7pt,
    edge-stroke: 0.7pt,
    spacing: (17mm, 6mm),
    node((0, 1), [0], name: <s0>, shape: circle, radius: 4mm),
    edge((-0.7, 1), <s0>, "-|>"),
    node((1, 0), [6], name: <s6>, shape: circle, radius: 4mm, extrude: (-2, 0)),
    node((2, 0), [7], name: <s7>, shape: circle, radius: 4mm, extrude: (-2, 0)),
    node((1, 1), [12], name: <s12>, shape: circle, radius: 4mm, extrude: (-2, 0)),
    node((2, 1), [13], name: <s13>, shape: circle, radius: 4mm, extrude: (-2, 0)),
    node((1, 2), [14], name: <s14>, shape: circle, radius: 4mm),
    node((2, 2), [15], name: <s15>, shape: circle, radius: 4mm, extrude: (-2, 0)),
    edge(<s0>, <s6>, "-|>", raw("="), label-side: left),
    edge(<s6>, <s7>, "-|>", raw("=")),
    edge(<s0>, <s12>, "-|>", raw(">")),
    edge(<s12>, <s13>, "-|>", raw("=")),
    edge(<s0>, <s14>, "-|>", raw("&"), label-side: right),
    edge(<s14>, <s15>, "-|>", raw("&")),
    node((2.75, 0), text(size: 9pt)[`==`], stroke: none),
    node((2.75, 1), text(size: 9pt)[`>=`], stroke: none),
    node((2.75, 2), text(size: 9pt)[`&&`], stroke: none),
  ),
  caption: [运算符 DFA 的一部分。双圈是接受状态；状态 14 不接受，单个 `&` 是非法字符],
) <fig-dfa>

== 最长匹配与边界处理

扫描时每到达一个接受状态就记下当时的状态与位置；无法继续转移时，回退到最后一次记录的位置。输入 `a>=b a> =b 1e 1e-3` 的实际输出如下：

```text
0:Ident:"a"    1:'>=':">="    2:Ident:"b"
3:Ident:"a"    4:'>':">"      5:'=':"="     6:Ident:"b"
7:IntConst:"1" 8:Ident:"e"    9:FloatConst:"1e-3"
```

- *`>=` 与 `>`。* 读到 `>` 时状态 12 已经接受，但下一个字符是 `=`，于是继续走到状态 13，得到一个 `>=`。中间有空格时在状态 12 停下，得到两个 Token。
- *`1e` 与 `1e-3`。* 读到 `e` 后还要看到数字才算指数。`1e` 后面没有数字，回退到 `1`，剩下的 `e` 成为标识符。这是需要退回多个字符的情形。
- *错误恢复。* 遇到非法字符时报错，并按 UTF-8 编码跳过一个完整字符，既保证扫描一定前进，也不会把一个汉字报成三个错误。

= 语法分析

== 文法类别与解析方法

采用手写的递归下降分析，每个非终结符对应一个函数。除少数位置外文法是 LL(1) 的：

- 语句以 `ID` 开头时，要多看一个 Token 来区分赋值 `x = ...` 与表达式语句 `f(x);`。
- 顶层以上下文关键字开头时，最多看到第三个 Token，用来区分 `pub` 修饰符和名字恰好叫 `pub` 的层。

== 左递归、左公因子与冲突

*左递归。* 左结合的表达式文法本来是左递归的，递归下降会无限递归。我们改写成 EBNF 的重复形式，再实现成循环：

$ "Add" -> "Add" + "Mul" | "Mul" quad arrow.r.double quad "Add" = "Mul" {(+ | -) "Mul"} $

循环每轮把已有结果作为新节点的左孩子，因此仍保持左结合。

*左公因子。* 变量引用和函数调用都以 `Ref` 开头。先读完 `Ref`，再看下一个 Token 是不是左括号。

*悬空 `else`。* `if (a) if (b) S1 else S2` 有两种解析方式。递归下降在内层 `if` 返回前就检查 `else`，自然归给最近的 `if`。

*错误恢复。* 语句出错后跳到分号、右花括号或语句关键字，顶层出错后跳到下一个定义的开头。这样一次编译可以报出多个互不相关的错误。每一层循环都检查位置是否前进，没有前进就强制跳过一个 Token，避免死循环。

== AST 节点设计

表达式和语句各只有一种结构体，用 `kind` 字段区分种类，后续阶段用 `switch` 分派。节点分为 `Unit`、`Layer`、`Func`、`Statement`、`Expression` 五层。括号和分号不进入 AST，但每个节点都保存源码位置，供后面所有阶段报错使用。`return x @ w + b;` 的语法树是：

```text
Return @2:5
  Binary + @2:18
    left: Binary @ @2:14
      left: Variable x @2:12
      right: Variable w @2:16
    right: Variable b @2:20
```

选择单一结构体而不是类层次，是因为节点种类少且固定，而处理节点的阶段多。代价是结构体里有一些对当前种类无意义的字段。

= 语义分析与符号表

== 符号表结构与作用域

符号表是散列表组成的栈。进入语句块时压入一张空表，离开时弹出，查找从栈顶向下进行。每个符号记录种类、类型，以及指向函数或层定义的指针。符号有七种：变量、常量、维度、权重、函数、层实例和层。

局部变量可以遮蔽外层的局部变量，但不能遮蔽常量、维度、权重、函数和层。限制维度是因为它会出现在报错信息里，同一个 `N` 如果指两个东西，诊断就无法理解。

多文件程序从入口文件开始，对导入图做深度优先遍历。正在访问的文件再次出现说明有循环依赖，编译器报出完整的环。每个文件先独立解析名字，检查 `pub` 可见性，再给顶层定义分配不冲突的内部名字，最后合并成一个程序。每个源码位置都带文件编号，所以跨文件的诊断仍指向正确的位置。

== 语义检查规则与错误定位

#tri(
  (auto, 2.2fr),
  caption: [语义检查的主要规则],
  [类别],
  [规则],
  [名字],
  [先定义后使用；同一作用域不能重名；不能重新定义内建函数],
  [类型],
  [只允许 `int` 到 `float` 的隐式转换；`Index` 不能参与算术运算；内建函数按实参类型选择重载],
  [控制流],
  [`break` 和 `continue` 只能在循环内；非 `void` 函数的每条路径都要有返回值],
  [维度],
  [隐式维度必须单独占据某个形参的一维，否则无法从实参反推],
  [副作用],
  [`forward` 不能直接或间接更新权重，沿调用图迭代传播到不动点],
)

返回路径的检查把每条语句映射到它的*出口集合*，即“顺序执行、返回、跳出、继续”的子集，再按语句结构合并：`if` 取两个分支的并集，语句序列在前面的语句不能顺序执行时忽略后面的部分。出口集合自底向上计算，是典型的综合属性。

错误定位依靠 AST 节点保存的位置。所有阶段把诊断写入同一个容器，最后按位置排序输出，附上源码行和 `^` 标记。同一位置只保留第一条错误。表达式出错后类型记为 `ERROR`，它与任何类型兼容，避免一处错误引出一串连锁报错。

== 典型错误示例

```c
const int N = 4;
int g(int a) {
    if (a > 0) { return a; }
}
void main() {
    int x = 1.5;
    N = 5;
    print(y);
    break;
}
```

```text
sem.tt:4:1: error: 函数 g 可能没有返回值就结束
sem.tt:6:13: error: 变量 x 的初值需要 int, 实际是 float
sem.tt:7:5: error: 不能给 N 赋值, 它不是变量
sem.tt:8:11: error: 未定义的名字: y
sem.tt:9:5: error: break 和 continue 只能出现在循环里
reject
```

第 1 节里忘记转置的程序在形状分析阶段被拒绝，并给出一组使它出错的具体取值：

```text
score.tt:2:22: error: 矩阵乘 @ 的内维不相等: 左 [B, T, D], 右 [B, T, D],
                      需要 D == T, 反例: D=3, T=2
        return softmax(q @ k, 2);
                         ^
```

= 中间表示设计

== 选用的 IR

中间表示是控制流图上的静态单赋值形式（SSA），层次为模块、函数、基本块、指令。下面的函数在循环里反复更新一个张量：

```c
Tensor[N, D] smooth(Tensor[N, D] x, Tensor[D, D] w, int steps) {
    int i = 0;
    while (i < steps) { x = relu(x @ w); i = i + 1; }
    return x;
}
```

对应的 IR 是：

```text
func @smooth(%x: Tensor[N, D], %w: Tensor[D, D], %steps: int) -> Tensor[N, D] {
entry:
  br loop
loop:  ; loop follow loop_end
  %x_1 = phi [%x, entry], [%x_2, body] : Tensor[N, D]
  %i = phi [0, entry], [%i_1, body] : int
  %t0 = cmp lt %i, %steps : int
  condbr %t0, body, loop_end
body:
  %t1 = matmul %x_1, %w : Tensor[N, D]
  %x_2 = relu %t1 : Tensor[N, D]
  %i_1 = add %i, 1 : int
  br loop
loop_end:
  ret %x_1
}
```

（为节省篇幅，省略了读取 `N`、`D` 的两条指令。）

指令分为五类：标量或带广播的逐元素运算；矩阵乘 `matmul`；内建算子与函数调用；读取权重、维度和形状标注的 `weight`、`dim`、`assert`；终结指令与 `phi`。与 LLVM IR 相比有两点不同：

- *每个张量值都带符号形状。* 它由形状分析填写，后面的优化直接使用。
- *保留结构化控制流的标记。* 条件跳转记录两个分支的汇合块 `merge`，循环头记录出口块 `follow`。这个做法取自 SPIR-V @spirv。

构造分两步。先把每个局部变量翻译成 `alloca`、`load`、`store`，不考虑 SSA；再由 mem2reg 提升：用 Cooper 等人的迭代算法 @cooper2001 求支配树，按支配边界插入 `phi` @cytron1991，沿支配树重命名，最后删除没有真正使用者的 `phi`。

== 选型理由

+ *形状随赋值变化。* `x = flatten(x, 1)` 前后的 `x` 形状不同。在 SSA 里它们是两个值，各有一个形状，分析结果直接存在值上，不需要为每个程序点维护一张表。
+ *汇合点显式。* 两个分支给同一变量赋不同形状时，冲突恰好体现在 `phi` 上，数据流分析只需在这里做合并。
+ *优化简单。* 纯指令的操作数相同，结果就相同，公共子表达式消除不必检查中间有没有重新赋值。

代价是生成 Python 时要把控制流图还原成 `if` 和 `while`，见 7.1 节。

= 代码生成与执行

== 代码生成与运行时结构

目标语言是调用 PyTorch @pytorch 的 Python。栈、寄存器和求导图分别由 Python 解释器和 PyTorch 管理，运行时只需要一个 273 行的模块 `toytensor_rt.py`，负责权重初始化、优化器、文件读写和动态形状检查。

#tri(
  (1fr, 1.6fr),
  caption: [IR 到 Python 的映射],
  [IR],
  [生成的代码],
  [`layer`],
  [`torch.nn.Module` 的子类，权重是成员变量],
  [顶层层实例],
  [模块级对象，登记到运行时，由优化器统一更新],
  [内建算子],
  [按模板展开成一行，如 `concat` 变成 `torch.cat([{0}, {1}], {2})`],
  [只用一次的标量表达式],
  [内联到使用处，减少临时变量],
  [`phi`],
  [前驱块末尾的一次元组赋值],
  [已证明的 `assert`],
  [不生成代码],
  [未证明的 `assert`],
  [调用 `rt.check`，失败时抛出 `ShapeError`],
)

*控制流还原。* Python 没有 `goto`。代码生成器从入口块开始递归输出，每次跳转按目标分情况处理：跳到当前循环头输出 `continue`，跳到当前循环的 `follow` 输出 `break`，跳到外层正在等待的 `merge` 什么也不写，其他情况就地展开。`merge` 块只在 `if` 之后输出一次。

*消去 `phi`。* 同一个块的多个 `phi` 在语义上同时执行。如果逐条翻译成赋值，`a, b` 互换会丢失一个值，教科书的解法是插入临时变量。Python 的元组赋值先算完右边再写左边，恰好就是并行复制：

```python
x_1, i = x, 0
while True:
    if not (i < steps):
        break
    t1 = x_1 @ w            # [N, D]
    x_2 = torch.relu(t1)    # [N, D]
    x_1, i = x_2, (i + 1)
return x_1
```

= 静态分析与优化

== 形状分析

形状分析是 SSA 上的前向数据流分析，也可以看成抽象解释 @cousot1977 的一个实例：用“形状”代替张量的具体内容来执行程序。

*抽象值。* 一个维度是关于维度变量的整系数多项式，或者未知 `?`。张量的抽象值是每维一个多项式，按下面的偏序构成格：

$ "未到达" quad < quad "秩已知，每维为多项式或 " ? quad < quad "秩未知" $

*传递函数。* 每种算子一条规则。例如 $[..., n, k] "@" [..., k', m]$ 要求 $k = k'$，得到 $[..., n, m]$；卷积的输出边长是

$ H' = floor((H + 2p - K) / s) + 1 . $

*合并。* `phi` 逐维比较各来源，相同则保留，不同则升为 `?`。

*终止性。* 每个值最多上升“秩 + 2”次，合并只升不降，所以迭代必然到达不动点。迭代途中的值不可靠，诊断要等稳定之后再单独扫描一遍输出。

维度是否相等归结为多项式是否相等，下面的性质保证了它可判定。

#theorem(title: [相等可判定])[
  设 $p, q$ 是变量 $x_1, ..., x_n$ 的整系数多项式。$p$ 与 $q$ 在所有正整数取值上相等，当且仅当合并同类项后的标准形相同。
]

#proof[
  只需证明：$r = p - q$ 在所有正整数点上为零时，$r$ 是零多项式。对 $n$ 归纳。$n = 1$ 时，非零多项式只有有限个根，而正整数有无穷多个，所以 $r = 0$。$n > 1$ 时，把 $r$ 写成 $sum_i c_i (x_1, ..., x_(n-1)) x_n^i$。固定前 $n - 1$ 个变量为任意正整数，得到关于 $x_n$ 的一元多项式，它有无穷多个根，于是每个 $c_i$ 在该点取零。由归纳假设，每个 $c_i$ 都是零多项式。
]

因此 `H*D` 与 `D*H` 的相等只需比较标准形，不需要 SMT 求解器。不相等时，编译器枚举小的正整数取值，找出反例放进报错信息。

向下取整会离开多项式的范围。系数能整除时直接化简，例如 $floor(2H \/ 2) = H$；否则把整个取整式当作一个不透明的变量，结构相同的仍能证明相等，其余情况如实报告“无法判断”。综合起来，每条要求有三种结论：成立则删除运行时检查，有反例则报错，无法判断则警告并保留运行时检查。

*跨函数。* 每个函数只按自己的签名检查一次。调用处把实参形状与形参逐维匹配，得到维度变量的绑定，再代入返回形状，相当于参数化类型的实例化。分析时间因此大致与代码量成正比。

== 值域分析

形状正确不代表下标合法。查表 `embedding(table, ids)` 要求 `ids` 的每个元素小于表的行数，这取决于元素的取值。值域分析为每个整数和 `Index` 值维护一个闭区间，端点同样是多项式，例如 `argmax(x, 1)` 在 `x` 为 $[B, C]$ 时值域是 $[0, C - 1]$。

- *条件收窄。* 区间保存在控制流图的边上。经过 `i < N` 的真边后，`i` 的上界收窄为 $N - 1$。
- *循环拓宽。* 循环头上每轮变化的端点直接放宽到无穷，保证终止，再由循环条件收窄回来。
- *函数摘要。* 按“函数、维度绑定、实参区间”缓存分析结果，所以同一个函数在不同调用处可以得到不同结论。

下面的程序有意保留两处风险，编译器能区分同一个 `lookup` 的两次调用：

```c
while (i <= N) { print(slice(x, 0, i, i + 1)); i = i + 1; }
Index ids = argmax(randn([32, 10]), 1);
print(lookup(ones([10, 4]), ids));
print(lookup(ones([5, 4]), ids));
```

```text
MAY_FAIL slice 可能越界或范围为空: 起点 [0, N], 终点 [1, N + 1]
SAFE     embedding 安全: 下标值域 [0, 9], 合法范围 [0, 9]
MAY_FAIL embedding 可能越界: 下标值域 [0, 9], 合法范围 [0, 4]
```

== 优化方法与依据

#tri(
  (auto, 1.5fr, 1fr),
  caption: [优化及其依据],
  [优化],
  [依据的分析或等价变换],
  [结果是否逐位相同],
  [常量折叠],
  [形状分析算出的整数，`size(x, 1)` 也能折叠],
  [是],
  [代数化简],
  [成对转置抵消、连续 `reshape` 合并、$x times 1.0 = x$],
  [是],
  [公共子表达式消除],
  [可用表达式；沿支配树维护表达式表],
  [是],
  [死代码消除],
  [活跃性；从有副作用的指令反向标记],
  [是],
  [分支折叠],
  [条件为常量时删除不可达块],
  [是],
  [矩阵链重排],
  [矩阵乘结合律与区间动态规划],
  [在舍入误差内],
)

除矩阵链重排外的优化反复执行到不再变化，然后重排一次；重排会产生新指令，所以再回到前面继续。

*矩阵链重排*是形状信息带来的优化。计算 $A_(p times q) B_(q times r)$ 需要 $p q r$ 次乘加，因此 $A B C$ 的两种结合顺序代价可以相差很多。课本上的矩阵链算法假设维数是具体数字，这里的代价是多项式：

$ m[i, j] = min_(i <= k < j) {m[i, k] + m[k + 1, j] + d_i d_(k + 1) d_(j + 1)} $

比较两个候选时要证明 $p <= q$ 对所有正整数成立。做法是令每个变量等于 1 加一个非负数，展开 $q - p$ 后系数全部非负就成立。这是充分条件，任何一次比较不出大小就放弃整串重排，保证不会越改越慢。

== 优化前后的 IR 对比

`examples/lowrank.tt` 是 LoRA 风格的低秩适配层，其中 `x` 是 $[N, 1024]$，`down` 和 `up` 分别是 $[1024, 8]$ 和 $[8, 1024]$。源程序写的是 `x @ (down @ up)`。

#block(breakable: false, grid(
  columns: (1fr, 1fr),
  gutter: 0.8em,
  [
    ```text
    ; 优化前: 15 条指令
    %t0 = weight down
    %t1 = weight up
    %t2 = matmul %t0, %t1
           : [1024, 1024]
    %delta = matmul %x, %t2
    %t3 = transpose %x, 0, 1
    %t4 = transpose %t3, 0, 1
    %t5 = weight base
    %plain = matmul %t4, %t5
    %t6 = add %plain, %delta
    %t7 = weight base
    %t8 = matmul %x, %t7
    %t9 = mul %t8, 1.0
    %t10 = add %t6, %t9
    ret %t10
    ```
  ],
  [
    ```text
    ; 优化后: 9 条指令
    %t0 = weight down
    %t1 = weight up
    %t2 = matmul %x, %t0
           : [N, 8]
    %delta = matmul %t2, %t1
    ; 两次转置抵消


    %t3 = weight base
    %plain = matmul %x, %t3
    %t4 = add %plain, %delta
    ; 读权重与矩阵乘重复, 被 CSE 合并

    ; 乘 1.0 被化简
    %t5 = add %t4, %plain
    ret %t5
    ```
  ],
))

几种优化互相配合：先抵消转置，`t4` 变成 `x`；再合并两次读 `base`，两次矩阵乘的操作数才相同，才能进一步合并。

== 语义等价性与效果

*等价性。* 前五种优化每一步都把一个值换成在所有执行中与它相等的值。SSA 保证操作数相同的纯指令结果相同，支配关系保证被复用的值已经算出。权重虽然会被优化器修改，但语言禁止 `forward` 更新权重，所以在一次 `forward` 内读权重是纯操作。会抛出越界异常的 `slice`、`embedding` 等指令不算纯指令，即使结果没有用到也不删除，否则优化会让本该报错的程序通过。矩阵链重排依据实数乘法的结合律，浮点下只在舍入误差内成立。

*实验验证。* 回归测试中的 15 个运行用例都执行三次（不优化、优化、保留全部动态检查），要求输出一致。

*效果。* 乘加次数从 $3145728 N + 8388608$ 降到 $1064960 N$。在 Apple M3 CPU 上，200 次前向的中位数从 45.1 ms 降到 14.0 ms，加速 3.2 倍。

对于没有冗余的程序，优化几乎不影响运行时间。Cells2Pixels 的两个训练程序，IR 指令数分别从 724 降到 519、从 662 降到 492，但主要时间花在卷积和大张量的逐元素运算上，详见 9.4 节。

= 实验与结果

== 测试用例

测试集共 99 项：词法 8，语法 9，语义 18，形状 32，运行 15，示例 5，多文件与值域 12。当前版本全部通过。@tab-cases 列出其中有代表性的 20 个。

#[
  #show figure: set block(breakable: true)
  #tri(
    (auto, auto, 2fr, 1.5fr),
    caption: [代表性测试用例。预期结果与实际结果全部一致],
    [用例],
    [类型],
    [考察内容],
    [预期],
    [`l02_operators`],
    [正常],
    [全部运算符，`>=` 与 `> =`],
    [Token 序列一致],
    [`l01_numbers`],
    [边界],
    [`1e`、`7.x` 的最长匹配回退],
    [`1` 与 `e` 分开],
    [`l08_open_comment`],
    [错误],
    [文件结尾时块注释未闭合],
    [报告注释起点],
    [`a01_precedence`],
    [正常],
    [运算符优先级与左结合],
    [AST 一致],
    [`a02_dangling_else`],
    [边界],
    [悬空 `else`],
    [归最近的 `if`],
    [`r04_many_errors`],
    [错误],
    [一个函数里三处语法错误],
    [三处都报出],
    [`a02_return_paths`],
    [正常],
    [多分支、循环中的返回路径],
    [接受],
    [`r08_hidden_dimension`],
    [错误],
    [`H * D` 无法反推],
    [拒绝并提示写 `dim H`],
    [`r09_update_in_forward`],
    [错误],
    [经过另一个函数间接更新权重],
    [拒绝],
    [`a01_commutative`],
    [正常],
    [$[B, D H]$ 当作 $[B, H D]$ 返回],
    [接受],
    [`a05_symbolic_pool`],
    [边界],
    [边长 $2H$ 的图像做 $2 times 2$ 池化],
    [证明结果为 $H$],
    [`a06_loop_invariant`],
    [正常],
    [循环中形状不变],
    [接受],
    [`r03_broadcast_symbols`],
    [错误],
    [$[N]$ 与 $[M]$ 相加],
    [拒绝，反例 $M=3, N=2$],
    [`r04_reshape_total`],
    [错误],
    [元素总数 $96B$ 变 $100B$],
    [拒绝],
    [`r10_kernel_too_big`],
    [错误],
    [$7 times 7$ 卷积核用于 $4 times 4$ 输入],
    [拒绝],
    [`w02_loop_changes`],
    [边界],
    [每轮拼接使形状翻倍],
    [警告，运行时检查],
    [`x04_swap`],
    [边界],
    [循环里三个变量轮换],
    [输出 `2 3 1`],
    [`x09_value_semantics`],
    [边界],
    [更新前取出的权重保持不变],
    [旧值 1，新值 0.5],
    [`x11_runtime_check`],
    [错误],
    [静态证明不了，运行时形状不符],
    [抛出 `ShapeError`],
    [`test_cycle`],
    [错误],
    [两个模块互相导入],
    [报告完整的环],
  ) <tab-cases>
]

== 静态结论与实际运行的对照

单个用例只能说明编译器在这些程序上正确。为了检验“完全通过的程序不会出形状错误”，我们做了变异测试：随机修改三个 MNIST 程序中与形状有关的一两处代码，再比较静态结论与实际运行结果。

#tri(
  (1fr, auto, auto),
  align: (left, right, right),
  caption: [5000 个变异程序的静态结论与运行结果（随机种子 2026）],
  [静态结论],
  [运行失败],
  [运行成功],
  [报错],
  [3388],
  [194],
  [有警告],
  [74],
  [362],
  [完全通过],
  [*0*],
  [982],
)

- *没有漏报。* 完全通过的 982 个程序全部能运行。
- *“报错但能运行”的 194 个程序*不能简单算作误报。静态检查要求函数对任意维度成立，而实验只运行了一组具体取值。例如 Transformer 示例的块数与每头宽度恰好都是 16，删掉一次转置后程序照样能跑，但算的已经不是注意力。
- *局限：* 变异的种子只有三个程序，覆盖的算子有限；运行时检查由同一个编译器生成，不是完全独立的标准。

另有一组实验检验控制流还原：随机生成只含整数运算的程序，同时写出语义相同的 Python 参考程序，2000 个程序在优化前后的输出都与参考一致（种子 1）。

== 示例程序

#tri(
  (auto, 1.6fr, auto, auto),
  align: (left, left, right, right),
  caption: [MNIST 上的结果，随机种子 0，各运行一次],
  [程序],
  [网络],
  [训练量],
  [测试正确率],
  [`mnist_mlp.tt`],
  [两层全连接],
  [2000 步],
  [96.5%],
  [`mnist_vit.tt`],
  [3 层视觉 Transformer],
  [3000 步],
  [96.3%],
  [`mnist_resnet.tt`],
  [带残差连接的卷积网络],
  [2 轮],
  [98.8%],
)

== 复刻 Cells2Pixels

为了检验语言能否用于真实规模的程序，我们考虑SIGGRAPH 2026论文 _Neural Cellular Automata: From Cells to Pixels_ @cells2pixels 的两个二维任务：从一个细胞长出一张图，以及 PBR 纹理合成。神经元胞自动机 @growing、SIREN 解码器 @siren、渲染器、LPIPS @lpips 与最优传输风格损失、样本池和训练循环全部用ToyTensor语言写在 `.tt` 文件里.

*静态检查。* 两个程序都以 `-Werror` 编译，没有任何形状警告；159 处下标检查（生长 59，纹理 100）全部静态证明安全。编译一个程序约 0.01 秒。

*数值一致性。* 两边使用相同的权重、起点和随机数，各走完整的一步训练：

#tri(
  (auto, auto, 1fr, 1fr, 1fr),
  align: (left, right, right, right, right),
  caption: [与原仓库的单步对照（单精度，RTX 4090）],
  [任务],
  [迭代步数],
  [ToyTensor 损失],
  [原仓库损失],
  [梯度最大相对误差],
  [生长],
  [56],
  [1.044960],
  [1.044960],
  [$4.8 times 10^(-5)$],
  [纹理],
  [123],
  [17.311672],
  [17.311672],
  [$7.0 times 10^(-6)$],
)

*完整训练。* 生长任务在一张 48GiB RTX 4090 上训练了 20000 步，用时 2 小时 10 分。损失从 1.04 降到 0.1 左右（@fig-loss）。每 4000 步重置一次样本池和学习率，所以每轮开头损失会回升，这是原方法的设计。训练后的模型从单个细胞出发迭代 512 步，输出与目标图的PSNR为 24.3 dB.

#figure(image("figures/growing_loss.pdf", width: 88%), caption: [生长任务的训练损失，每 250 步记录一次]) <fig-loss>

#figure(
  image("figures/growing_frames.png", width: 92%),
  caption: [从单个细胞开始生长的过程，依次为第 1、10、20、30、45、60、90、119 步],
)

#figure(
  grid(
    columns: (1fr, 1fr),
    gutter: 1em,
    image("figures/growing_target.png", width: 92%), image("figures/growing_result.png", width: 92%),
    [(a) 目标图], [(b) 迭代 512 步的输出],
  ),
  caption: [目标图与 ToyTensor 程序训练后的输出。鳞片的大尺度纹理与颜色基本还原，细小鳞片比目标图模糊],
)

*训练速度。* 两边固定相同的迭代步数（生长 64，纹理 80），在独占的 RTX 4090 上各走 30 步，去掉前 10 步后取中位数，结果见 @tab-speed。“半精度”指原仓库自带的 fp16，以及用测试脚本把 ToyTensor 生成的两个网络改为 bf16；“编译”指再用 `torch.compile` 编译胞自动机的一步和解码器。后两种配置目前不是 ToyTensor 编译器的功能，只用来估计改进空间。

#[
  #let h(body) = table.cell(colspan: 2, align: center, strong(body))
  #figure(
    caption: [训练一步的耗时（毫秒）与显存峰值（GiB）],
    kind: table,
    {
      set text(size: 9.2pt)
      set par(leading: 0.6em, justify: false, first-line-indent: 0pt)
      table(
        columns: (auto, 1fr, 1fr, 1fr, 1fr),
        align: (left, right, right, right, right),
        stroke: none,
        inset: (x: 5pt, y: 4.5pt),
        table.hline(stroke: 0.8pt),
        [], h[生长], h[纹理],
        table.hline(stroke: 0.4pt, start: 1, end: 3),
        table.hline(stroke: 0.4pt, start: 3, end: 5),
        [*配置*], [*ToyTensor*], [*原仓库*], [*ToyTensor*], [*原仓库*],
        table.hline(stroke: 0.5pt),
        [单精度], [391], [398], [387], [411],
        [半精度], [313], [297], [377], [397],
        [单精度 + 编译], [349], [381], [364], [372],
        [半精度 + 编译], [285], [268], [358], [366],
        table.hline(stroke: 0.4pt),
        [显存，单精度], [24.3], [24.6], [19.0], [29.3],
        [显存，半精度], [17.0], [16.6], [17.2], [27.2],
        table.hline(stroke: 0.8pt),
      )
    },
  ) <tab-speed>
]

- *精度相同时速度基本持平。* 单精度下 ToyTensor 在生长任务上快 2%，纹理任务上快 6%。算子级剖析显示，生长任务两边的 GPU 总时间几乎相同，因为执行的是同样的卷积。
- *与原仓库的默认配置相比没有速度优势。* 原仓库默认使用半精度。ToyTensor 目前只生成单精度代码，生长任务因此慢约 32%，纹理任务则基本持平。
- *纹理任务的显存峰值低约 35%。* 我们没有进一步查明这一差别的来源。
- *纹理任务的速度差别来自权重是否参与训练。* 原仓库没有冻结损失函数中的 VGG，每步都计算一遍用不到的梯度；冻结之后它降到 350 毫秒，反而比 ToyTensor 快，因为它缓存了目标图的特征，ToyTensor 每步重算。ToyTensor 只有 `param` 声明的张量才会训练，读入的 VGG 权重天然是常量，不会出现这类疏漏。

== 结果分析

*符合预期的结果。* 完全通过的程序没有出现运行失败；优化前后输出一致；复刻程序的损失与原实现在六位小数上相同。这几项结果互相独立，分别检验了分析、变换和代码生成。

*不符合或低于预期的结果。*

- *优化对大程序几乎没有提速。* 低秩适配层快了约 3 倍，Cells2Pixels 的指令数也减少了四分之一以上，但每步耗时不变（优化前后都是 391 毫秒和 387 毫秒）。原因是被删掉的多是读维度、变形这类几乎不耗时的指令，卷积等算子没有冗余。指令数不是张量程序的好度量，应当看各算子的实际计算量。
- *误报比例与写法有关。* 窗口尺寸含变量时（例如对任意 `H` 做无填充卷积）总会警告，因为 $H = 1$ 时确实不合法。复刻 Cells2Pixels 时，我们把边长写成 `16 * R` 才消除这类警告。

= 原理反思

== 知识点映射

#tri(
  (auto, 1.2fr, 1.2fr, 1.5fr),
  caption: [实现内容与课程知识点的对应],
  [阶段],
  [实现内容],
  [课程知识点],
  [体现方式],
  [词法],
  [`step_dfa_transition`],
  [正则式、DFA],
  [状态转移函数与接受状态表分开],
  [词法],
  [`scan_fraction`],
  [最长匹配],
  [记录最后接受位置，失败时回退],
  [语法],
  [`parse_or` 至 `parse_prim`],
  [优先级文法、消除左递归],
  [每个优先级一层函数，重复写成循环],
  [语法],
  [`sync`、`sync_top`],
  [恐慌模式错误恢复],
  [跳到同步符号集合后继续],
  [语义],
  [`scopes_` 栈],
  [符号表、嵌套作用域],
  [进入块压栈，离开弹栈],
  [语义],
  [`check_expression`],
  [综合属性、语法制导翻译],
  [子节点类型决定父节点类型],
  [语义],
  [`check_effects`],
  [调用图上的不动点],
  [副作用从被调者传给调用者],
  [模块],
  [`modules.cpp`],
  [图的深度优先遍历],
  [活动栈检测循环依赖],
  [IR],
  [`lower_logical`],
  [布尔表达式的短路翻译],
  [用条件跳转代替求值],
  [IR],
  [`mem2reg.cpp`],
  [支配树、支配边界、SSA],
  [插入并重命名 `phi`],
  [分析],
  [`ShapeChecker::run`],
  [数据流分析、格与不动点],
  [合并只升不降，稳定后报诊断],
  [分析],
  [`ranges.cpp`],
  [区间分析、拓宽、过程间分析],
  [边上收窄，循环头拓宽，函数摘要],
  [分析],
  [`infer_call`],
  [参数化类型的实例化],
  [匹配形参求绑定，代入返回形状],
  [优化],
  [`cse.cpp`、`dce.cpp`],
  [公共子表达式、死代码消除],
  [支配树上的表达式表；反向标记],
  [优化],
  [`solve_chain`],
  [代价模型与动态规划],
  [代价是多项式],
  [生成],
  [`write_copies`],
  [SSA 解构、并行复制],
  [一次元组赋值],
  [生成],
  [`write_fork`、`write_loop`],
  [控制流结构化],
  [按 `merge`、`follow` 还原],
)

== 设计权衡


*生成 PyTorch 代码还是自己执行。* 自己写解释器可以展示完整的运行时，但要实现卷积、自动求导和 GPU 支持，与研究问题无关。生成 PyTorch 代码还带来一个意外的好处：它可以充当独立的标准答案，变异测试和梯度对照都依赖这一点。代价是底层的内存分配与算子融合不受我们控制，9.4 节的速度结果就受此限制。


*自定义语言还是分析 Python。* 前面已经说明选择自定义语言的理由。这里补充它在后期显现的代价：每用到一个新算子，都要先在编译器里加一条规则。复刻 Cells2Pixels 时，我们一共补充了 19 个内建函数。好在内建函数由表驱动，逐元素算子只需一行模板，下标类的算子才需要同时写形状规则和值域规则。这个代价是线性的，而且每加一个，以后所有程序都能受到检查。

*递归下降还是 LR。* LR 能处理更多文法，并能自动发现冲突。我们选递归下降，主要看重报错：函数里清楚地知道“正在解析哪个结构、缺了什么”，可以直接写出“变量声明必须带初值，缺少 '='”。代价是文法与代码要手工保持一致，也没有工具替我们检查二义性。对于这种规模的文法，代价可以接受；如果文法频繁变动，我们会倾向于使用生成器。

*在 AST 上分析还是在 SSA 上分析。* 在 AST 上推导形状更直接，也不需要还原控制流。但这样必须为每个程序点保存“变量到形状”的映射，并分别处理 `if` 和循环的合并，`break` 与提前返回会让合并逻辑变得零散。转成 SSA 后，所有合并都集中在 `phi`，形状分析的主循环只有几十行，优化也能复用同一套结构。代价集中在一处，即代码生成时的控制流还原。我们认为把复杂性集中在一处，好过分散在每个分析里。

*结构化标记还是通用的重构算法。* 从任意控制流图恢复 `if` 和 `while` 需要较复杂的算法。源语言没有 `goto`，所有控制流生来就是结构化的，我们选择在生成 IR 时记下 `merge` 和 `follow`，而不是丢掉再重新推断。代价是每个修改控制流的优化都要维护这两个标记。这提醒我们：降低 IR 层次时丢弃的信息，后面往往要花更大代价找回来。

*多项式还是 SMT 求解器。* 求解器的表达力更强，可以处理取整和不等式。多项式标准形的优点是结果可预测：相等问题一定有答案，速度快，失败时能说清原因。我们放弃了一部分表达力，对取整式保守处理，换来整个编译器没有外部依赖，编译约 700 行的项目只要 0.01 秒。

*逐函数检查还是内联展开。* 形状分析只看签名，每个函数分析一次；值域分析按调用上下文分别分析。两者选择不同，是因为形状有签名可以作为约定，而值域没有写在类型里，不看调用处就什么也证明不了。同一个编译器里，两种分析处在精度与代价的不同平衡点上。

*三种结论还是两种结论。* 只要求“正确的程序都能通过”或只要求“通过的程序都正确”，实现起来都更简单。我们选择在证明不了时给出警告，并把检查留到运行时。好处是既不漏掉问题，也不拒绝合理的程序；代价是编译器要同时维护静态与动态两套检查，还要保证它们判断一致。`-Werror` 选项把最终的决定权交给使用者：写库的人可以要求全部得证，做实验的人可以先跑起来。


== 困难与解决

*困难一：优化与“会变的权重”之间的冲突。* 公共子表达式消除要求被合并的指令是纯的，但权重在训练中会被优化器修改。按 PyTorch 的惯例原地更新时，`before = scale(); sgd(...); print(before)` 会打印出更新后的值，因为 `before` 与权重共享内存。这样一来，读权重就不是纯操作，程序的含义还会取决于是否发生了复制。

我们先把期望的“值语义”写成测试（`x09_value_semantics`），再分两部分解决：运行时更新权重时换上新张量，不修改旧张量；语言层面禁止 `forward` 直接或间接更新权重，由调用图上的副作用分析保证。两条规则合起来，在一次 `forward` 内读同一个权重必然得到同一个值，合并才是安全的。这个经历说明，优化是否正确往往不取决于优化本身，而取决于语言语义有没有给它留出依据。

*困难二：随机裁剪的宽度证明不了。* 纹理任务要在随机位置裁出 $L times L$ 的图块：

```c
int top = randint(0, SIZE - L + 1);
return slice(x, 2, top, top + L);
```

宽度显然是 $L$，但最初的编译器报了警告。推导出的维度是 `?`，原因在于信息丢失：`top` 来自随机数，它的符号值是未知；未知加 $L$ 仍是未知；两个未知相减还是未知。分析只看到了两个独立的未知数，忘了终点是由起点算出来的。

解决办法是在 SSA 上多看一步：如果终点的定义恰好是“起点 + k”，宽度就是 $k$，不管起点是多少。值域分析中也有同样的处理。这是非关系型抽象域的典型缺陷，每个变量单独抽象，变量之间的关系就丢了。更一般的解决办法是使用能表达差值关系的抽象域，我们只针对最常见的模式做了处理。

*困难三：在没有梯度操作的语言里复刻梯度归一化。* 原仓库在反向传播之后、更新权重之前，把每个权重的梯度除以它的范数。ToyTensor 没有“梯度”这种值，`adam(loss, lr)` 一次完成反向传播和更新，中间没有插入操作的位置。

一种做法是把梯度加入语言，但这会带来新的类型和求值顺序问题，改动很大。我们改用一个前向什么都不做的算子 `unit_grad(x)`，只在反向时把流回 `x` 的梯度归一化。难点是保证等价：同一个权重在几十步迭代中被使用，必须先把各步的梯度加起来再归一化，而不是每步各自归一化后相加。把 `unit_grad` 放在循环之外、只调用一次，各步的梯度就会先在它的输出上累加。等价性由对照脚本确认，所有权重梯度的相对误差不超过 $5 times 10^(-5)$。

这里还能看到“不增加语言概念”与“容易理解”之间的矛盾。`unit_grad` 让语言保持简单，但它的作用发生在读者看不见的反向过程中，放错位置（例如放进循环里）程序照样能编译、能训练，只是结果不同。形状检查对这类错误无能为力，目前只能靠注释和对照实验保证。

== 局限与改进

+ *`reshape` 只核对元素总数。* 把 $[B, T, H D]$ 直接变成 $[B, H, T, D]$ 时总数正确、含义错误，编译器检查不出来。改进方向是给维度加上名字或来源，让变形必须说明如何拆分。
+ *区间无法表示变量之间的关系。* 困难二中的处理只覆盖一种模式。若重做，我们会从一开始就采用能记录“$x - y <= c$”的差分约束域，把切片、循环下标统一处理。
+ *不能归纳循环中变化的形状。* 每轮长度翻倍的张量只能得到 `?`。
+ *签名不能写前提条件。* 对任意 `H` 的无填充卷积总会警告。允许写 `where H >= 3`，就能把检查转移到调用处。
+ *没有精度分析。* @tab-speed 说明，半精度加编译可以让生长任务每步从 391 毫秒降到 285 毫秒。直接套用 PyTorch 的自动混合精度却几乎没有效果，因为生成的代码把偏置写成单独的加法，单精度的偏置会把结果提升回单精度。合适的做法是把精度也当作一种抽象值，由编译器推导每个值需要的精度并插入转换。
+ *优化以函数为单位，也没有循环不变量外提。* 渲染坐标、目标图特征这类每步相同的计算会被重复执行。外提需要先证明被外提的函数调用是纯的，现有的副作用分析已经提供了一半条件。
+ *递归下降没有二义性检查，测试也不完整。* 变异测试的种子程序只有三个，应当把 Cells2Pixels 也加入种子。

== 对课程的新认识

*“分析”与“优化”其实是同一件事的两种用途。* 学习时，数据流分析总是作为优化的准备出现。在这个项目里，同一份形状信息先用来报错，再用来删除运行时检查，最后用来计算矩阵乘的代价。编译器真正的核心是“对程序知道些什么”，优化只是其中一种用法。

*局部规则加上合适的组合方式，可以得到全局结论。* 编译器里没有任何一段代码“理解”整个网络。每条形状规则只管一个算子，每个函数只按自己的签名检查，`phi` 只合并相邻的前驱。但这些局部判断组合起来，可以断言一个有几百条指令、分布在八个文件里的训练程序对任意维度都没有形状错误。文法产生式、属性文法和数据流方程也是这样工作的：定义局部关系，由统一的算法求出整体的解。

*“无法判断”是一种有价值的结论。* 直觉上，检查器只需区分对与错，但任何静态分析都会遇到证明不了的程序。如果把它归为正确，就破坏了“通过即安全”的承诺；归为错误，又会拒绝大量正常程序。明确的第三种结论加上运行时检查，让编译器既诚实又可用。它是不可判定性在工程上的一种回应。

*各阶段之间靠约定连接。* 单个阶段的正确性容易测试，两个阶段对同一件事的理解是否一致则容易被忽略，例如某条指令算不算纯、`phi` 的来源块在删除基本块后是否仍然对应。`verify_module` 就是为此编写的，它检查 IR 必须满足的规则。一个清楚的中间表示不只是数据结构，也是阶段之间的契约。

*度量方式也是设计的一部分。* 第一次测速时，我们得到的结果是比原仓库快一倍多。两边执行的卷积相同，这个数字不合理；剖析后发现，当时同一张显卡上还有别的任务，独占重测后差别只有 2%。 编译课上常用指令条数衡量优化效果。对张量程序这会误导人：读一个维度和做一次卷积都是一条指令，耗时相差几个数量级。我们的代价模型只统计矩阵乘的乘加次数，所以在低秩适配层上有效，在以卷积和逐元素运算为主的程序上就没有用武之地。优化之前先弄清时间花在哪里，比多写几个优化 pass 更重要。

*编译技术不只用于编译通用语言。* 课程以 C 的子集为对象，容易让人以为它的用途就是生成汇编。这次的目标语言是 Python，数据是张量，没有寄存器分配，但正则式、文法、符号表、SSA 和数据流分析几乎原样适用。PyTorch 2 的 `torch.compile` @pytorch2 也采用了类似路线：捕获计算图，再做变换和代码生成。领域改变的是抽象值和代价模型，方法本身没有变。

= 分工说明与参考文献

== 分工与工具使用说明

// TODO: 按实际情况填写
#tri(
  (auto, 2fr, auto),
  caption: [小组成员分工],
  [成员],
  [工作内容],
  [贡献比例],
  [易守拙],
  [词法分析,语法分析,语义分析,IR,符号多项式,一部分优化,实验与测试],
  [50%],
  [杨研亮],
  [词法分析,语法分析,优化后的IR,一部分优化,实验与测试],
  [50%],
)

*代码来源。* 本项目由《编译系统实践》Pineapple-snow-iii小组项目 Compiler-Practice派生。沿用并扩展的部分有词法分析器、语法分析器骨架、支配树与 mem2reg、SSA。删除了 RISC-V 后端和只服务于原语言的优化。没有使用 ANTLR、Flex、Bison 等生成工具。两位同学均来自于这个小组.

*人工智能工具的使用。* 
- 一部分优化、Cells2Pixels 的 ToyTensor 程序、为它补充的内建函数和对照脚本由 Claude 编写。
- 本报告的初稿由 Claude 根据源码和实验日志撰写。

== 参考文献

#bibliography("refs.bib", title: none)

#pagebreak()
#set heading(numbering: none)
= 附件

== 附件一：核心代码片段

*形状分析的不动点迭代*（`src/Impls/shape_rules.cpp`，`ShapeChecker::run` 的主循环）：

```cpp
report_ = false;
bool changed = true;
while (changed) {
    changed = false;
    for (BasicBlock* bb : dt.order) {
        for (Value* x : bb->insts) {
            if (ready(x) && join_fact(x, infer(x))) {
                changed = true;
            }
        }
    }
}
```

*合并*（同一文件）。新结果只能让旧值上升，这是终止性的依据：

```cpp
Shape join_shape(const Shape& a, const Shape& b) {
    const bool quiet = a.quiet || b.quiet;
    if (!a.known || !b.known || a.dims.size() != b.dims.size()) {
        return unknown_shape(quiet);
    }

    Shape joined = a;
    joined.quiet = quiet;
    for (size_t i = 0; i < a.dims.size(); ++i) {
        joined.dims[i] = join_poly(a.dims[i], b.dims[i]);
    }
    return joined;
}
```

*代价为多项式的矩阵链动态规划*（`src/Impls/algebra.cpp`，`solve_chain` 的内层循环）：

```cpp
for (int k = i; k < j; ++k) {
    const Poly last = bounds[i] * bounds[k + 1] * bounds[j + 1];
    const Poly candidate = table.cost[i][k] + table.cost[k + 1][j] + last;
    if (table.cut[i][j] < 0 || proved_less(candidate, table.cost[i][j])) {
        table.cost[i][j] = candidate;
        table.cut[i][j] = k;
    } else if (candidate != table.cost[i][j] &&
               !proved_less(table.cost[i][j], candidate)) {
        return false;   // 比较不出大小, 放弃重排
    }
}
```

*神经元胞自动机的一步*（`projects/Cells2Pixels/lib/nca.tt`）：

```c
pub Tensor[B, C, H, W] update(Tensor[B, C, H, W] s, Tensor[4, 1, 3, 3] filters,
                              Tensor[F, C * 4, 1, 1] expand, Tensor[F] bias,
                              Tensor[C, F, 1, 1] project) {
    Tensor z = perceive(s, filters);
    Tensor hidden = relu(conv2d(z, expand, 1, 0) + reshape(bias, [1, F, 1, 1]));
    Tensor gate = positive(rand([B, 1, H, W]) - 0.5);
    return s + conv2d(hidden, project, 1, 0) * gate;
}
```

== 附件二：完整测试用例

全部用例在仓库的 `tests/` 目录，每个 `.tt` 文件配有同名的基准文件。文件名以 `a` 开头的应被接受，`r` 开头应被拒绝，`w` 开头应给出警告，`x` 开头会实际运行。运行方式：

```sh
cmake -S . -B build && cmake --build build -j8
python3 scripts/test.py                        # 全部回归测试
.venv/bin/python scripts/fuzz.py 5000 2026     # 9.2 节的变异测试
.venv/bin/python scripts/fuzz_flow.py 2000 1   # 控制流对照
.venv/bin/python scripts/bench.py              # 8.5 节的耗时
```

== 附件三：仓库链接

#link("https://github.com/whoisKIWIIZZZ/Compiler-Supplementary")

== 附件四：演示视频链接

#link("https://github.com/whoisKIWIIZZZ/Compiler-Supplementary/blob/main/video/renders/ToyTensor-Qwen3.mp4")

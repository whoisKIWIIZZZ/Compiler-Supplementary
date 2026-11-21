#import "@preview/unofficial-whu-lab-report:0.1.1": *

#show: whu-report.with(
  school: "武汉大学计算机学院",
  category: "本科生课程设计报告",
  title: [#text(font: "New Computer Modern")[ToyC] 编译器前端:词法,语法与语义分析],
  major: "计算机科学与技术",
  course-name: "编译系统实践",
  instructor: "伍春香",
  student-id: text(font: "New Computer Modern")[2024302092002,2024302183034, 2024300001103,2024302131276],
  student-name: "扶阳,杨研亮,易守拙,张明宇",
  semester: text(font: "New Computer Modern")[2026-2027-1],
  deadline: text(font: ("New Computer Modern", "Songti SC"))[2026年11月21日],
  grade: false,
  date: "二○二六年十一月",
  show-declaration: true,
 signature: stack(
    dir: ltr,
    spacing: 0.4em,
    image("./figures/ysz.PNG"),
    image("./figures/YYL.JPG"),
    image("./figures/ZMY.PNG"),
        rotate(-90deg, image("./figures/FY.JPG")),
  ),
  mono-font: ("New Computer Modern Mono", "Songti SC"),
  cn-serif: ("New Computer Modern", "Songti SC"),
  cn-sans: ("New Computer Modern Sans", "Heiti SC"),
)
#set text(lang: "zh", region: "cn")
#show figure.where(kind: raw): set figure(supplement: [代码])
#show "，": ","
#show "。": "."
#show "、": ","
#show "：": ":"
#show "；": ";"
= 实验概述

== 实验目标

本实验是《编译系统实践》课程的前半部分: 为 ToyC 语言实现编译器前端, 包括词法分析、语法分析与(选做的)语义分析三个阶段. ToyC 是 C 语言的一个子集, 只有 `int` 与 `void` 两种类型, 没有全局变量、数组与指针, 支持函数定义与递归调用、`const` 常量、`if`/`else`、`while`、`break`/`continue`、短路逻辑运算等. 整个编译器的最终目标是生成 RV64GC 汇编, 链接课程运行时库 `libtoyc.a` 后在 `qemu-riscv64` 上运行; 本报告只讨论已经完成的前端部分.

本项目由队伍 Pineapple-Snow-iii 合作完成, 组员为张明宇、易守拙、杨研亮、扶阳. 实现语言为 C++17, 使用 CMake 构建, 不依赖任何词法/语法生成器(如 Flex、Bison、ANTLR), 词法分析器与语法分析器均为手写.

== 编译器驱动接口

编译器为单一可执行文件 `compiler`, 源码统一从标准输入读入, 结果写到标准输出, 诊断信息写到标准错误. 模式由命令行开关选择:

#figure(
  table(
    columns: (auto, 1fr, auto),
    align: (center, left, center),
    [*开关*], [*功能*], [*阶段*],
    [`-token`], [输出 Token 序列; 存在词法错误时先输出 `reject` 与错误行号], [词法],

    [`-ast`], [输出 `accept`, 或输出 `reject` 与按行号升序排列的错误行], [语法 + 语义],

    [`-dump-ast`], [调试模式, 把整棵 AST 连同源码位置缩进打印], [语法],
    [`-ir` / `-asm`], [中间代码 / 目标代码(后续阶段)], [后端],
  ),
  caption: [编译器命令行模式],
)

各阶段之间通过三个接口头文件衔接: `token.h`(词法 → 语法)、`ast.h`(语法 → 语义 / IR 生成)以及贯穿全程的 `diagnostics.h`. 整体数据流如下:

#figure(
  ```text
  源码 (stdin)
     │  tokenize()                 lexer.cpp
     ▼
  vector<Token>  ── -token ──▶ 输出 Token 序列
     │  parse_token_sequence()     parser.cpp
     ▼
  Unit* (AST)    ── -dump-ast ─▶ 打印语法树
     │  check_program_semantics()  sema.cpp
     ▼
  Diagnostics    ── -ast ──────▶ accept / reject + 行号
  ```,
  caption: [前端数据流],
)

== 错误收集机制

按照组内约定, 前端各阶段一律不使用 C++ 异常. 所有错误通过 `Diagnostics` 对象收集: 每条记录包含源码位置(1 基准的行列号)与报错文字. 发现错误后分析继续推进, 以便一次报出尽可能多的错误. 输出时提供两种格式:

- `print_reject`: 评测用格式, 写到 stdout. 先输出一行 `reject`, 再按行号稳定排序后逐行输出 `<0 基准行号> <信息>`;
- `print_human_readable`: 给人看的格式, 写到 stderr, 形如 `error: 3:5: Lack of ';'`.

课程评测要求行号以 0 为基准, 而内部位置以 1 为基准记录, 这一转换只在 `print_reject` 中做一次, 避免各阶段各自减一导致错位.

= 词法分析

== Token 设计

`TokKind` 枚举为每个关键字、运算符、界符各分配一个取值, 而不是按"关键字""运算符"这样的大类归并, 这样语法分析时可以直接用 `kind(TokKind::KwWhile)` 判断, 不需要再比较字符串. Token 一共 33 种:

#figure(
  table(
    columns: (auto, 1fr),
    align: (center, left),
    [*类别*], [*成员*],
    [标识符 / 常量], [`Ident`, `IntConst`],
    [关键字(9)], [`int void const if else while break continue return`],
    [运算符(16)], [`+ - * / % = == != < > <= >= && || !`],
    [界符(6)], [`( ) { } ; ,`],
    [特殊], [`Eof`(序列结尾), `Error`(仅在词法器内部使用)],
  ),
  caption: [Token 种类],
)

每个 `Token` 记录种类、源文本原样(`lexeme`)、首字符位置(`loc`)以及整数常量的数值(`value`). `-token` 模式的输出格式由课程逐字符比对, 因此输出拼写(`token_spelling`)与整行格式(`format_token`)集中写在 `token.h` 中, 其他模块不得自行拼接. 输出行形如 `13:Ident:"p1"`、`14:'*':"*"`.

== 扫描流程

词法分析的入口是 `tokenize`, 核心是每次扫描一个 Token 的 `scan_next_token`. 它采用*最长匹配*原则, 流程为:

+ *换行规范化*: `tokenize` 先把 `CR` 与 `CRLF` 统一成 `LF`, 之后行列号只需按 `\n` 累加.
+ *跳过空白与注释* (`skipsth`): 循环跳过空格、制表符、换行、`//` 行注释和 `/* */` 块注释, 块注释内部的换行照常累计行号. 若块注释直到文件末尾都没有闭合, 以注释起点报告 `unterminated comment`.
+ *标识符与关键字*: 首字符属于 `[A-Za-z_]` 时取最长前缀 `[A-Za-z0-9_]*`, 再查关键字表确定种类.
+ *整数常量*: 首字符为数字时取最长前缀 `[0-9]*` 并转换为数值. 转换时一旦超过 $2^31$ 就立即停止累加, 防止 `long long` 溢出; 上界取 $2^31$ 而非 $2^31 - 1$, 是为了让 `-2147483648` 能够作为"一元负号 + 常量"正确表示. 注意负号不属于常量本身, 而由语法分析作为一元运算处理.
+ *运算符与界符*: 运行一个手工构造的 DFA (见下节).
+ 以上都不匹配时, 报告非法字符, 并*至少消费一个完整字符*, 保证扫描前进.

== 运算符 DFA 与最长匹配

运算符与界符共 22 种, 其中存在公共前缀(如 `<` 与 `<=`, `=` 与 `==`, `!` 与 `!=`), 且 `&`、`|` 单独出现时不是合法 Token. 为此构造了一个 24 个状态的 DFA, 状态 0 为起点, 接受状态与 Token 种类的对应关系用常量表 `dfa_accepting_kinds` 描述:

#figure(
  table(
    columns: 6,
    align: center,
    [*状态*], [*接受*], [*状态*], [*接受*], [*状态*], [*接受*],
    [1], [`+`], [9], [`!=`], [17], [`||`],
    [2], [`-`], [10], [`<`], [18--23], [`( ) { } ; ,`],
    [3--5], [`* / %`], [11], [`<=`], [], [],
    [6], [`=`], [12 / 13], [`>` / `>=`], [], [],
    [7], [`==`], [14], [`&` (不接受)], [], [],
    [8], [`!`], [15 / 16], [`&&` / `|` (不接受)], [], [],
  ),
  caption: [运算符 DFA 的接受状态],
)

扫描时每走一步调用 `step_dfa_transition`, 每到达一个接受状态就记下"最后一次接受"的状态与位置; 当没有转移可走时, 回退到最后一次接受的位置并输出相应 Token. 这就是标准的最长匹配回退. 例如输入 `<=` 会走 $0 -> 10 -> 11$, 输出 `<=`; 输入 `&x` 走到状态 14 后无路可走, 而 14 不是接受状态, 且此前也没有接受过, 因此报告非法字符 `&`.

== 词法错误处理

非法字符的处理有两个细节:

- *按 UTF-8 字符整体消费*: 源码中可能出现中文等多字节字符. 若只消费一个字节, 剩余的续字节会被反复报成多个非法字符. `char_length` 根据 UTF-8 首字节判断字符长度, 并检查续字节是否合法, 合法则整字符消费, 否则退化为消费一个字节. 这样 `x = x + 中 2;` 只会报一条 `illegal character '中'`.
- *报错文字转义*: 反斜杠输出为 `'\\'`, 单引号用双引号包裹输出为 `"'"`, 其余字符用单引号包裹, 与课程期望输出一致.

词法错误不产生 Token, 只记录诊断; 扫描继续进行, 所以一个文件中的所有非法字符都会被报告. `-token` 模式下若存在错误, 先输出 `reject` 与各错误行, 空一行后再输出所有合法 Token:

#figure(
```text
reject
2 illegal character '$'
3 illegal character '#'
...
11 illegal character "'"
12 illegal character '中'

0:'int':"int"
1:Ident:"main"
...
  ```,
  caption: [`l30_illegal_everywhere.c` 的词法输出(节选)],
)

= 语法分析

== 文法

ToyC 文法以课程官方站点为准, 整理如下(省略了表达式内部的分层):

```text
CompUnit  -> FuncDef+
FuncDef   -> ('int' | 'void') ID '(' [Param (',' Param)*] ')' Block
Param     -> 'int' ID
Block     -> '{' Stmt* '}'
Stmt      -> Block | ';' | Expr ';' | ID '=' Expr ';'
           | 'int' ID ['=' Expr] ';' | 'const' 'int' ID '=' Expr ';'
           | 'if' '(' Expr ')' Stmt ['else' Stmt]
           | 'while' '(' Expr ')' Stmt
           | 'break' ';' | 'continue' ';' | 'return' [Expr] ';'
Expr      -> LOrExpr
LOrExpr   -> LOrExpr '||' LAndExpr | LAndExpr
LAndExpr  -> LAndExpr '&&' RelExpr | RelExpr
RelExpr   -> RelExpr ('<'|'>'|'<='|'>='|'=='|'!=') AddExpr | AddExpr
AddExpr   -> AddExpr ('+'|'-') MulExpr | MulExpr
MulExpr   -> MulExpr ('*'|'/'|'%') UnaryExpr | UnaryExpr
UnaryExpr -> ('+'|'-'|'!') UnaryExpr | PrimaryExpr
PrimaryExpr -> ID | NUMBER | '(' Expr ')' | ID '(' [Expr (',' Expr)*] ')'
```

需要注意: 赋值在 ToyC 中是*语句*而不是表达式, 因此表达式文法中没有 `=`; 局部变量允许省略初值(`int a;`), 而 `const int` 必须带初值.

== AST 设计

AST 只使用两种节点结构体 `Expression` 与 `Statement`, 用 `kind` 字段区分具体种类, 使用方通过 `switch (node->kind)` 分派. 每种节点只使用与其种类相关的字段, 其余字段保持默认值. 这种"胖节点"设计放弃了类层次与虚函数, 换来的是结构简单、遍历代码直白, 后续 IR 生成与语义分析都可以用同一套 `switch` 写法.

#figure(
  table(
    columns: (auto, 1fr, auto),
    align: (center, left, left),
    [*节点*], [*种类*], [*`loc` 取值*],
    [`Expression`], [`NUMBER VARIABLE UNARY BINARY CALL`], [常量 / 名字 / 运算符 Token],

    [`Statement`], [`BLOCK EMPTY EXPR ASSIGN DECL IF WHILE BREAK CONTINUE RETURN`], [关键字 / 名字 / `{`],

    [`Func`], [返回类型、名字、形参表、函数体 `BLOCK`], [函数名],
    [`Unit`], [函数列表与文件末尾位置 `end_loc`], [`Eof`],
  ),
  caption: [AST 节点概览],
)

每个节点都记录 `loc`, 并在 `ast.h` 中逐一约定"取哪个 Token 的位置", 因为语义分析的报错行号必须与课程期望一致. 例如 `BINARY` 取运算符的位置(常量除零报这一行), `BLOCK` 额外记录 `}` 的位置 `rbrace_loc`(int 函数缺少返回值时报这一行), `Unit` 记录 `Eof` 的位置(缺少 `main` 时报这一行). 括号与分号不进入 AST.

== 递归下降分析

语法分析器 `Parser` 是手写的递归下降分析器. 语句层根据当前 Token 直接分派: `{` 进入语句块, `int`/`const` 进入声明, `if`/`while`/`break`/`continue`/`return` 各自进入对应子程序; 唯一需要向前看两个 Token 的地方是区分赋值语句与表达式语句——当前是标识符且下一个是 `=` 时为赋值, 否则当作表达式语句.

*表达式与左递归消除.* 上述表达式文法是左递归的, 不能直接用递归下降实现. 我们按优先级从低到高分为 7 层, 每层把左递归改写为循环:

$
  "AddExpr" -> "MulExpr" space (("+" | "-") space "MulExpr")^*
$

对应的代码结构为"先解析一个下一层的左操作数, 然后只要当前 Token 属于本层运算符, 就解析右操作数并与左操作数合并成新节点, 作为新的左操作数", 这样自然得到左结合的语法树:

```cpp
Expression* parse_add() {
    Expression* lhs = parse_mul();
    while (lhs && (kind(TokKind::Plus) || kind(TokKind::Minus))) {
        const Token& tok = consume();
        BinaryOp op = tok.kind == TokKind::Plus ? BinaryOp::ADD : BinaryOp::SUB;
        Expression* rhs = parse_mul();
        if (!rhs) {
            break;
        }
        lhs = build_binary(op, tok.loc, lhs, rhs);
    }
    return lhs;
}
```

#figure(
  table(
    columns: (auto, auto, auto, auto),
    align: center,
    [*层次*], [*函数*], [*运算符*], [*结合性*],
    [1 (最低)], [`parse_or`], [`||`], [左],
    [2], [`parse_and`], [`&&`], [左],
    [3], [`parse_rel`], [`< > <= >= == !=`], [左],
    [4], [`parse_add`], [`+ -`], [左],
    [5], [`parse_mul`], [`* / %`], [左],
    [6], [`parse_unary`], [一元 `+ - !`], [右],
    [7 (最高)], [`parse_prim`], [常量、变量、调用、括号], [—],
  ),
  caption: [表达式优先级分层],
)

*悬空 else.* `parse_if` 在解析完 then 分支后立即尝试匹配 `else`, 因此 `else` 总是与最近的未配对 `if` 结合, 符合 C 语言的约定, 无需额外处理.

== 错误恢复

为了一次报出多个语法错误, 分析器采用 *panic-mode* 错误恢复:

- 报错位置取"发现错误时手上那个意外 Token 的位置". 例如 `int x = 1` 后缺分号, 错误在遇到下一行的 `return` 时被发现, 因此报下一行(0 基准行号为 2), 这与课程期望一致.
- *语句级同步* `sync()`: 跳过 Token 直到 `;` `}` `if` `while` `return` 之一; 停在 `;` 时将其消费, 其余同步符留给外层继续解析.
- *顶层同步* `sync_top()`: 函数定义之外遇到错误时, 跳到下一个 `int`/`void`, 即下一个函数定义的开头.
- *避免重复报错*: `finish_statement` 在语句开始时记下诊断数量, 若本条语句内部已经报过错, 就直接同步, 不再重复报"缺少分号".
- *保证前进*: 块解析与顶层循环都记录本轮开始时的位置, 若一轮下来位置没有前进, 就强制消费一个 Token, 杜绝死循环.
- *多余的 `else`*: 报告 `unexpected 'else'` 后, 把它后面那条语句解析完再丢弃, 否则后面的花括号会配错对, 引发大量连锁错误.

语法错误信息统一为 `Lack of ...` 形式, 共 12 种: `Lack of ';'`、`Lack of ')'`、`Lack of '}'`、`Lack of expression`、`Lack of function definition` 等.

== 调试输出

`-dump-ast` 模式把整棵树缩进打印, 每个节点一行, 带 `@行:列` 位置, 子节点用 `left:`/`right:`、`cond:`/`then:`/`else:`、`arg0:` 等前缀标明角色. 下面是 `a03_if_else.c` 中 `toyc_entry` 函数的输出:

#figure(
  ```text
  Func int toyc_entry @1:5
    Block @2:1 end=10:1
      Decl int x @3:9
        Number 3 @3:13
      If @4:5
        cond: Binary > @4:11
          left: Variable x @4:9
          right: Number 2 @4:13
        then: Block @4:16 end=6:5
          Assign x @5:9
            Binary + @5:15
              left: Variable x @5:13
              right: Number 1 @5:17
        else: Block @6:12 end=8:5
          ...
      Return @9:5
        Variable x @9:12
  ```,
  caption: [`-dump-ast` 输出示例],
)

= 语义分析

语义分析(`sema.cpp`)只在语法无错时运行, 由类 `SemaChecker` 对 AST 做一次遍历, 同时完成作用域检查、类型检查、常量传播与控制流检查.

== 符号表与作用域

符号表实现为*作用域栈* `vector<unordered_map<string, Symbol>>`. 查找时从栈顶向栈底逐层查找, 实现"最近绑定"; 声明时只在栈顶作用域中检查重名. 作用域规则如下:

- 最外层为全局作用域, 预置运行时库函数 `int getint()` 与 `void putint(int)`, 然后按源码顺序登记各函数. 因此*调用尚未定义的函数*会被报告为未声明(用例 `m07_forward_call`), 而函数可以递归调用自身.
- 形参与函数体最外层语句*共用同一个作用域*, 所以 `int f(int a) { int a = 1; }` 是重复声明.
- 函数体内每个嵌套的 `{}` 块开一个新作用域, 允许内层声明遮蔽外层的同名变量, 也允许局部变量遮蔽同名函数(用例 `m11_shadow_function`).

`Symbol` 记录名字是函数还是变量、是否为常量、返回类型、形参个数、声明位置, 以及常量的编译期值.

== 检查项目

#figure(
  table(
    columns: (1fr, auto, auto),
    align: (left, left, left),
    [*错误*], [*报错位置*], [*测试用例*],
    [使用未声明的变量或函数, 或把变量当函数调用], [使用处], [`m01`],
    [同一作用域重复声明(含形参)], [后一次声明的名字], [`m02` `m12`],
    [实参个数与形参不符], [函数名], [`m03`],
    [把 `void` 函数调用的结果当作值使用], [函数名], [`m04` `m13`],
    [`break`/`continue` 出现在循环外], [关键字], [`m05`],
    [给 `const` 常量赋值], [左侧名字], [`m06`],
    [调用未定义的函数(不支持前向调用)], [函数名], [`m07`],
    [`int` 函数存在不返回值的路径], [函数体的 `}`], [`m08` `m10`],
    [除数/模数为编译期常量 0], [`/` 或 `%`], [`m09`],
    [`void` 函数返回值 / `int` 函数 `return;`], [`return`], [—],
    [缺少 `main` 或 `main` 签名不是 `int main()`], [文件末尾 / 函数名], [—],
  ),
  caption: [语义检查项目],
) <sema-cases>

*类型检查.* 表达式检查返回 `ExpInfo`, 其中类型取 `INT`、`VOID`、`ERROR` 三者之一. 运算符的操作数、条件表达式、初值与赋值右值都要求是 `INT`(`require_integer_type`), 遇到 `VOID` 就报错并改为 `ERROR`. `ERROR` 类型向上传播时不再报错, 从而抑制同一表达式中的连锁诊断.

*报错去重.* `SemaChecker::error` 维护一个已报告行号的集合, 同一行只记录第一条语义错误, 避免一个根本原因在同一行刷出多条报错.

== 常量传播

为了检查"常量除零"和精确判断控制流, 语义分析在遍历表达式时同时做常量折叠: 数字字面量是常量; 用常量表达式初始化的 `const int` 变量会把值记在符号表里, 后续引用时取出; 一元与二元运算在操作数都是常量时直接计算. 短路运算还做了特殊处理: `0 && x` 与 `1 || x` 即使 `x` 不是常量, 结果也是常量.

例如用例 `m09_const_zero`:

```c
int main() {
 const int x = 2;
 return 1 / (x - 2);
}
```

`x` 的值 2 被记录, `x - 2` 折叠为 0, 于是在 `/` 处报告 `constant division or remainder by zero`.

== 控制流分析: 出口集合

"`int` 函数是否在所有路径上都返回了值"是语义分析中最微妙的部分. 一种朴素做法是只看最后一条语句是不是 `return`, 但它无法处理 `if`/`else` 两边都返回、`while (1)` 死循环等情况. 我们为每条语句计算一个*出口集合*, 表示控制流离开这条语句的可能方式:

$
  E(s) subset.eq {"NEXT", "RETURN", "BREAK", "CONTINUE"}
$

其中 NEXT 表示执行完后顺序落到下一条语句. 各语句的计算规则为:

- 简单语句(声明、赋值、表达式、空语句): $E = {"NEXT"}$; `return`: $E = {"RETURN"}$; `break`/`continue`: $E = {"BREAK"}$ / ${"CONTINUE"}$.
- 语句块 $s_1 s_2 dots s_n$: 从 ${"NEXT"}$ 开始, 只要当前集合还含有 NEXT, 就把 NEXT 替换为下一条语句的出口集合; 一旦 NEXT 消失, 后续语句不可达, 其出口不再计入.
- `if`: $E = E("then") union E("else")$, 没有 else 时 $E("else") = {"NEXT"}$; 若条件是编译期常量, 则只取实际会执行的那一支.
- `while`: 循环自己消费掉 BREAK 与 CONTINUE, 只把 RETURN 向外传播:
  $
    E("while") = (E("body") inter {"RETURN"}) union cases(
      {"NEXT"} & "if 条件不是常量真, 或循环体含 BREAK",
      emptyset & "否则",
    )
  $
  条件为常量假时循环体不会执行, $E = {"NEXT"}$.

最后, 若函数体的出口集合中仍含有 NEXT, 说明存在一条路径会走到函数末尾而没有返回值, 于是在函数体的 `}` 处报错.

这里一个关键的设计是*出口集合保留 BREAK 而不只记录 RETURN*. 考虑用例 `m10_unreachable_return`:

```c
int main() {
 while (1) {
 break;
 return 1;
 }
}
```

循环体中 `break` 之后的 `return 1` 不可达. 按块的规则, `break` 让 NEXT 消失, 循环体的出口为 ${"BREAK"}$, 不可达的 `return` 不会被计入; 而循环体含 BREAK 使 `while` 的出口包含 NEXT, 函数因此可能不返回值, 正确报错. 如果分析只看"是否出现过 return", 这里就会被不可达的 `return` 骗过. 相反, 对 `while (1) { ... return x; }` 这类没有 break 的死循环, 出口中没有 NEXT, 不会误报(用例 `a14_constant_loop_return`).

= 测试与结果

== 测试框架

我们编写了统一的测试驱动 `scripts/test.py`, 按与评测平台相同的接口(源码走 stdin、结果走 stdout)运行编译器并比对输出:

- `-token`: 逐字比较 `.token` 文件, 并检查退出码为 0;
- `-ast`: 比较 `.check-ast` 的首行(`accept`/`reject`)以及后续各错误行的行号.

标准输出只显示每个用例的 PASS/FAIL, 差异详情、耗时与汇总写入 `tests/lexical.log` 与 `tests/syntax.log`. 脚本会自动调用 CMake 构建后再测试.

== 测试用例设计

测试用例遵循"一个用例只针对一条语言规则或一个边界情况"的原则, 每个 `.c` 文件配对一个期望输出文件.

#figure(
  table(
    columns: (auto, auto, 1fr),
    align: (left, center, left),
    [*分组*], [*数量*], [*覆盖内容*],
    [词法 `l01`--`l20`], [20], [关键字、运算符、界符、数字、标识符边界、注释边界、空白、运算符紧邻(最长匹配)等],

    [词法 `l21`--`l30`],
    [10],
    [各类非法字符: 符号、标点、引号与反斜杠、非 ASCII 字符、注释中的非法字符、文件末尾的非法字符],

    [语法正确 `a01`--`a14`],
    [14],
    [赋值、分支、循环、函数调用、作用域遮蔽、短路求值、void 函数、多参数、递归、常量循环返回],

    [语法错误 `s01`--`s08`], [8], [缺分号、缺右括号、缺操作数、未闭合块、while 缺条件、错误声明、连续运算符、多余 else],

    [语义错误 `m01`--`m13`], [13], [见 @sema-cases 中列出的各类语义错误],
  ),
  caption: [测试用例分布],
)

== 测试结果

在 macOS (Apple Clang, CMake Release 构建) 上运行全部测试:

```sh
python3 scripts/test.py -token
python3 scripts/test.py -ast
```

结果为*词法 30/30 全部通过, 语法与语义 35/35 全部通过*. 部分典型用例的输出如下:

#figure(
  table(
    columns: (auto, 1fr, auto),
    align: (left, left, left),
    [*用例*], [*输入要点*], [*输出*],
    [`s01_missing_semicolon`], [第 2 行 `int x = 1` 缺分号], [`reject` / `2 Lack of ';'`],

    [`s04_unclosed_block`], [文件结束前缺 `}`], [`reject` / `3 Lack of '}'`],
    [`m04_void_value`], [`int value = noop();`], [`4 void expression used as a value`],

    [`m08_missing_return`], [`if (x) return 1;` 后无返回], [`3 int function may exit ...`],

    [`m09_const_zero`], [`1 / (x - 2)`, `x` 为常量 2], [`2 constant division ... by zero`],

    [`a03_if_else`], [正常的 if/else 程序], [`accept`],
  ),
  caption: [典型用例输出(行号为 0 基准)],
)

== 可视化工具

为便于调试与展示, 我们用 Python 编写了 `scripts/visualize.py`, 在本地启动一个网页: 左侧为带 C 语言语法高亮与输入辅助的源码编辑器, 右侧显示所选模式下编译器的 stdout 与 stderr, 并可将 AST 以树形展示.

#figure(
  image("figures/demo-token.png", width: 100%),
  caption: [词法分析演示],
)

#figure(
  image("figures/demo-accept.png", width: 100%),
  caption: [语法分析通过(accept)],
)

#figure(
  image("figures/demo-tree.png", width: 100%),
  caption: [语法树可视化],
)

#figure(
  image("figures/demo-reject.png", width: 100%),
  caption: [语法 / 语义错误(reject)],
)

= 总结与体会

== 遇到的问题与解决

- *报错行号对不上.* 课程要求行号以 0 为基准, 且语法错误要报在"发现错误的那个 Token"上. 最初各处各自减一, 曾出现错位. 后来统一为内部全部记录 1 基准位置, 只在 `print_reject` 输出时转换一次, 并在 `ast.h` 中逐一写明每种节点的 `loc` 取哪个 Token.
- *连锁报错.* 一个缺失的括号或多余的 `else` 会让后续解析全部错位, 刷出一长串错误. 我们通过 panic-mode 同步、"本语句已报错则不再报缺分号"、多余 else 吞掉后续语句, 以及语义阶段的 `ERROR` 类型传播与同行去重解决.
- *非 ASCII 字符.* 中文字符按字节处理会被报成三个非法字符, 加入 UTF-8 长度判断后整字符消费.
- *不可达的 return.* 如前文 `m10` 所示, 仅判断"是否有 return"会误判, 最终设计了出口集合分析.
- *编译器 return 值.* 实验文档中要求编译器在 reject 时返回非零值, 而希冀平台实际评测时要求返回零, 最终以希冀平台评测为准.

== 体会

手写词法与语法分析器让我们对课本上的概念有了具体的认识: DFA 的最长匹配需要"记住最后一次接受状态并回退"; 左递归文法改写成循环后, 结合性与优先级自然体现在调用层次中; 而真正花费精力的往往不是正确程序的分析, 而是错误程序的恢复与精确定位. 在团队协作上, 我们在 `AGENTS.md` 中约定了分支模型、提交信息格式、命名与注释规范, 并以三个接口头文件(`token.h`、`ast.h`、`diagnostics.h`)作为分工边界, 使多人能够并行开发而不互相阻塞. 后续阶段将在现有 AST 上实现 IR 生成与 RV64GC 目标代码生成.

#pagebreak()
#show: appendix-style

= 附录

== 源代码组织

#figure(
  table(
    columns: (auto, auto, 1fr),
    align: (left, right, left),
    [*文件*], [*行数*], [*内容*],
    [`src/headers/token.h`], [96], [Token 种类与输出格式],
    [`src/headers/diagnostics.h`], [68], [诊断收集与两种输出格式],
    [`src/headers/lexer.h` / `lexer.cpp`], [117 / 325], [词法分析器],
    [`src/headers/ast.h` / `ast.cpp`], [169 / 15], [AST 定义与节点创建],
    [`src/headers/parser.h` / `parser.cpp`], [18 / 783], [递归下降分析器与 AST 打印],

    [`src/headers/sema.h` / `sema.cpp`], [17 / 385], [语义分析],
    [`src/main.cpp`], [149], [编译器驱动],
    [`scripts/test.py`], [—], [自动化测试驱动],
    [`scripts/visualize.py`], [—], [本地可视化网页],
  ),
  caption: [前端相关源文件],
)

== 最长匹配扫描核心代码

```cpp
// 运算符与界符: 跑 DFA, 记住最后一次接受的状态, 供最长匹配回退.
int st = 0;
bool acc = false;
int ast = 0, ap = 0, al = 0, ac = 0;
while (p < n) {
    const int next_state = step_dfa_transition(st, source[p]);
    if (next_state == -1) {
        break;
    }
    st = next_state;
    advance(source, p, l, c);
    if (dfa_accepting_kinds[st] != TokKind::Error) {
        acc = true;
        ast = st;
        ap = p;
        al = l;
        ac = c;
    }
}
if (acc) {
    // 回退到最后接受的位置
    p = ap;
    l = al;
    c = ac;
    tok.kind = dfa_accepting_kinds[ast];
    tok.lexeme = string(source.substr(start, p - start));
    return {tok, p, l, c};
}
```

== 语句块与 while 的出口集合计算

```cpp
int SemaChecker::check_statement_block(Statement* node, bool enter_scope) {
    if (enter_scope) {
        scopes_.emplace_back();
    }
    int exits = NEXT;
    for (Statement* child : node->stmts) {
        int child_exits = check_statement(child);
        if (exits & NEXT) {
            exits = (exits & ~NEXT) | child_exits;
        }
    }
    if (enter_scope) {
        scopes_.pop_back();
    }
    return exits;
}

// check_statement 中 WHILE 分支
case StatementKind::WHILE: {
    ExpInfo condition = require_integer_type(node->cond);
    ++loop_depth_;
    int body_exits = check_statement(node->body);
    --loop_depth_;
    if (condition.constant && !*condition.constant) {
        return NEXT;
    }
    int exits = body_exits & RETURN;
    if (!condition.constant || (body_exits & BREAK)) {
        exits |= NEXT;
    }
    return exits;
}
```

#pagebreak()

#teacher-comment()

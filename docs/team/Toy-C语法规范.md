更多语法要求参考 <https://lightsmilew.github.io/compiler-principles/docs/reference/grammar>。

### 开始符号

开始符号为 CompUint。

### 产生式

```
CompUnit    -> FuncDef+

FuncDef     -> ('int' | 'void') ID '(' [ Param (',' Param)* ] ')' Block
Param       -> 'int' ID

Block       -> '{' Stmt* '}'

Stmt        -> Block
            | ';'
            | Expr ';'
            | ID '=' Expr ';'
            | 'int' ID [ '=' Expr ] ';'
            | 'const' 'int' ID '=' Expr ';'
            | 'if' '(' Expr ')' Stmt [ 'else' Stmt ]
            | 'while' '(' Expr ')' Stmt
            | 'break' ';'
            | 'continue' ';'
            | 'return' [ Expr ] ';'

Expr        -> LOrExpr
LOrExpr     -> LAndExpr | LOrExpr '||' LAndExpr
LAndExpr    -> RelExpr | LAndExpr '&&' RelExpr
RelExpr     -> AddExpr
            | RelExpr ('<' | '>' | '<=' | '>=' | '==' | '!=') AddExpr
AddExpr     -> MulExpr
            | AddExpr ('+' | '-') MulExpr
MulExpr     -> UnaryExpr
            | MulExpr ('*' | '/' | '%') UnaryExpr
UnaryExpr   -> PrimaryExpr | ('+' | '-' | '!') UnaryExpr
PrimaryExpr -> ID
             | NUMBER
             | '(' Expr ')'
             | ID '(' [ Expr (',' Expr)* ] ')'
```

### 终结符

- 标识符（ID）：识别符合 C 规范的标识符。正则表达式：`[_A-Za-z][_A-Za-z0-9]*`
- 整数（NUMBER）：识别十进制整数常量。正则表达式：`(0|[1-9][0-9]*)`
- 空白字符和注释：忽略空白字符和注释。空白字符包括空格、制表符、换行符等；注释规范与C语言一致：
    + 单行注释以 // 开始，到最近的换行符前结束。
    + 多行注释以 /\* 开始，以最近的 \*/ 结束。

### 语义约束

- 程序结构：必须包含一个名为 main、参数列表为空、返回类型为 int 的函数作为入口点。
- 函数：支持传入若干 int 类型参数，返回值可为 int 或 void。函数只能声明在全局作用域且名称唯一，不能声明在函数体内。函数不能作为值来储存、传递或运算。函数调用必须写在被调函数声明之后（支持递归）。返回类型为 int 的函数必须在每一条可能的执行路径上通过 return 语句返回一个 int 类型的值。返回类型为 void 的函数可以不包含return 语句，如果包含，则不能有返回值。
- 语句：包括语句块（由大括号包围的语句序列）、空语句（只有分号）、表达式语句（表达式加分号）、变量赋值、变量声明、if-else 条件分支、while 循环、break、continue 和 return。语法和语义与 C 语言一致：没有返回值的函数调用表达式不能作为 if/while 条件或赋值语句的右值；break 和 continue 只能出现在循环中。
- 变量声明：支持声明 32 位有符号整数（int）类型的局部变量，每个变量声明语句只声明一个变量，且必须带有初始化表达式。变量的使用必须发生在声明之后。变量的作用域规则与 C 语言一致：变量的生命周期从声明点开始，到所在作用域结束时结束；函数形参在函数体内可见；语句块 Block 会创建新的作用域；内层作用域会屏蔽外层作用域的同名变量。
- 表达式：支持逻辑运算、关系运算、算术运算、括号表达式、变量引用、字面值和函数调用等 C 语言中的常见表达式。运算符的优先级、结合性和计算规则等与 C 语言一致：逻辑与、逻辑或运算符遵循“短路计算”规则；非零视为“真”、零视为“假”；除数不能为零。

### token 形式

token 形式为 <序号>:<类型>:<内容>，如 `0:'int':"int"`、`1:Ident:"main"`。序号为从 0 开始编号的 token 列表的顺位，类型为文法中的非终结符，内容为符号或常量等。
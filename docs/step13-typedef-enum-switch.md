# Step 13：typedef、enum、switch 与 goto

## 目标

```c
typedef struct Node { int val; struct Node *next; } Node;
typedef Node *List;
enum Op { ADD, SUB, MUL = 10, DIV };

int apply(enum Op op, int a, int b) {
    switch (op) {
    case ADD: return a + b;
    case SUB: return a - b;
    case MUL: return a * b;
    default:  break;
    }
    return b ? a / b : 0;
}

int main() {
    int i = 0;
again:
    if (++i < 3) goto again;
    return apply(MUL, i, 7);   /* 21 */
}
```

## 1. typedef：C 语法的“上下文相关”之处

`typedef` 在语法上被当作一个**存储类说明符**（和 static/extern 同一位置，tcc 中也是 `VT_TYPEDEF`）：
`declSpec` 把它作为 `Storage::Typedef` 带回，声明符照常解析，最后不分配存储，
而是在符号表里登记一个 `SymKind::Typedef` 的符号，类型就是声明符算出的类型：

```c
typedef int I, *PI, A3[3];   /* I = int, PI = int*, A3 = int[3] */
```

难点在于：**一个标识符是不是类型名，只有查符号表才知道**。

```c
T * x;      /* T 是 typedef 名 → 声明指针 x；否则 → 乘法表达式 */
(T) - 1     /* T 是 typedef 名 → 类型转换；否则 → 减法 */
```

所以 `isTypeToken()` 对标识符要查一次符号表（`isTypedefName`）。这就是常说的
“lexer hack”：词法/语法分析需要语义信息。tcc 也是如此（`parse_btype` 中查 `sym_find`）。

另一处细节：typedef 名只有在**还没有其他类型说明符**时才算类型：

```c
typedef int T;
void f() { long T = 5; }   /* 这里的 T 是变量名，遮蔽了外层的 typedef */
```

块内用同名变量遮蔽 typedef 后，`syms_.lookup("T")` 找到的是变量，`T` 就重新变回普通标识符。

同一作用域中以**完全相同的类型**重复 typedef 是允许的（C11），类型不同则报错。
不支持函数类型的 typedef（`typedef int F(int);`），因为本项目没有函数指针。

## 2. enum

```c
enum Color { RED, GREEN = 5, BLUE };   /* RED=0, GREEN=5, BLUE=6 */
```

- **枚举类型**：表示与 `int` 完全相同（4 字节有符号），只是 `Type::isEnum = true` 并带有标签名，
  打印类型时显示为 `enum Color`。它与 int 兼容，可以互相赋值。
- **标签**：与 struct/union 共用标签名字空间，所以 `struct S` 与 `enum S` 冲突时报“不同种类的标签”。
  `enum E` 不带花括号时必须已经定义过（C 不允许不完整的枚举类型）。
- **枚举常量**：登记在**普通标识符**名字空间中，`SymKind::EnumConst`，值由 `constExpr()` 计算，
  省略时为前一个值 + 1；值必须在 int 范围内。允许最后一个逗号 `enum { A, B, }`。

在表达式中遇到枚举常量，`pushIdent` 直接压入一个 int 立即数 —— 它是真正的编译期常量，
因此可以用作数组长度、case 标签、全局变量初始化值。

## 3. switch：先跳过，后分派

单遍编译器生成 switch 的难点：分派代码要知道所有 case 的值与地址，
而这些信息要等整个 switch 体解析完才知道。办法是把分派代码放到**体的后面**：

```
        <e>  → 提升为 int/unsigned/long，存入临时槽 [rbp+slot]
        jmp DISPATCH
BODY:   ...
case1:  ...            ← case 只登记 (值, 当前地址)，不生成任何代码
case2:  ...
        jmp 出口       ← 体正常结束时不能“掉进”分派代码
DISPATCH:
        mov rax, [rbp+slot]
        cmp rax, 值1 ; je case1
        cmp rax, 值2 ; je case2
        jmp default（没有 default 则到出口）
出口:                  ← break 跳到这里
```

实现要点：

- 解析体之前，把 `breakChain_` 换成 switch 自己的出口链表；`continueChain_` **不变**，
  所以 switch 中的 `continue` 跳向外层循环。
- `switch_` 指向当前最内层的 `SwitchCtx`（类型、case 列表、default 地址），嵌套时保存/恢复。
- `case` 的值先用 `constExpr()` 求出，再转换为控制表达式（提升后）的类型：
  `unsigned` 开关里的 `case -1` 等价于 `case 4294967295`。重复的值报错。
- `CodeGen::genSwitch` 生成线性比较序列：值在 imm32 范围内用 `cmp r, imm32`，否则先 `mov` 到临时寄存器。
  tcc 会把 case 排序后生成**二分查找**，case 很多时更快；线性比较更便于阅读。

为什么要把值存进临时槽而不是留在寄存器里？因为体中的代码会任意使用寄存器，
分派代码执行时寄存器早已不是原来的值了。

## 4. goto 与标签

标签的作用域是**整个函数**（而不是块），而且有独立的名字空间（`typedef int T;` 时 `T:` 仍可作标签）。
`labels_` 是每个函数一张的表：名字 → {是否已定义, 地址, 跳转链}。

- `goto L;`：L 已定义（向后跳）→ `gjmpAddr(L.addr)`；未定义（向前跳）→ 把跳转挂到 L 的链表上。
- `L:`：记录地址，并 `gsym` 回填链表上所有向前的 goto —— 与 break/continue 完全相同的机制。
- 函数结束时，还有未定义的标签就报错。

识别标签只需向前看一个 token：`标识符 ':'`。块里遇到 `T:` 时即使 T 是 typedef 名，也按标签处理。

## 5. 限制

- 不支持函数类型的 typedef；
- switch 使用线性比较，没有跳转表/二分查找；
- 不检查“跳过变量初始化跳入作用域”之类的情形（C 中这本来也是合法的）。

## 测试

`tests/test_typedef_enum_switch.cpp`：typedef 标量/指针/数组/结构体（含自引用链表与匿名结构体）、
类型转换与 sizeof 中的 typedef 名、变量遮蔽 typedef、重复 typedef；枚举常量的默认递增、显式值、
负值、引用前面的常量、用作数组长度与全局初始化值、枚举类型作参数与变量、局部枚举遮蔽全局变量；
switch 的穿透与 break、default 位于中间、无匹配、嵌套 switch、switch 中的 continue、
char/unsigned/long 控制表达式；goto 向前/向后跳、跳出多层循环；以及各类错误信息。

# Step 07：比较、条件码值与控制流语句

## 目标

```c
int main() {
    int count = 0;
    for (int n = 2; n < 100; n++) {
        int prime = 1;
        for (int d = 2; d * d <= n; d++)
            if (n % d == 0) { prime = 0; break; }
        if (prime && n != 1) count++;
    }
    return count > 20 ? count : -1;
}
```

本步加入：`if/else`、`while`、`do-while`、`for`（含 `for (int i = ...)`）、
`break/continue`、`&&`、`||`、`?:`，并把比较运算改为“延迟物化”。

## 1. 比较结果不急着变成 0/1：VKind::Cmp（tcc 的 VT_CMP）

上一步中 `a < b` 生成 `cmp; setl; movzx`，得到 0/1。但绝大多数比较
直接用在 `if (a < b)` 中，此时我们真正需要的只是一条 `jl/jge`。

tcc 的做法：比较运算之后，值栈顶记为 `VT_CMP`，`c` 字段保存条件码，
**值仍然留在 CPU 标志位中**。之后：

| 使用方式            | 生成的代码                         |
|---------------------|------------------------------------|
| `if/while` 测试     | `genTest` 直接生成 `jcc`           |
| 作为普通值参与运算  | `gv()` → `load()` 生成 `setcc+movzx` |
| `!` 取反            | 只把条件码最低位翻转（`cc ^ 1`），不生成代码 |

x86 的条件码编码中，互为相反的条件码只差最低位（`je=4 / jne=5`、
`jl=0xC / jge=0xD`……），所以取反只是一个异或。

**风险**：标志位很脆弱，任何算术指令都会破坏它。因此
`vpush`/`vswap`/`saveRegs`/`genOpInt` 在可能生成新指令之前，都会检查
栈顶是否为 `Cmp/Jmp`（`isFlagLike`），是则先 `gv()` 物化。tcc 中 `vsetc`
里的 `if (vtop->r == VT_CMP) gv(RC_INT)` 也是同样的保护。

## 2. 跳转链表（tcc 的 gjmp / gsym）

单遍编译器生成向前跳转时并不知道目标地址。tcc 的经典技巧是：
**把待回填的跳转串成链表，next 指针就放在跳转指令自己的 rel32 字段中**。

```
text: ... e9 [00 00 00 00] ... 0f 84 [p1 .. .. ..] ... e9 [p2 .. .. ..]
               ↑ p1                     ↑ p2                ↑ 链表头 = p3
        链表：p3 → p2 → p1 → 0（结束）
```

- `gjmp(chain)`：生成 `jmp rel32`，在 rel32 里写入旧链表头，返回新链表头（本条指令 rel32 的位置）。
- `gjcc(cc, chain)`：同上，但生成条件跳转。
- `gsym(chain)`：目标确定后，沿链表把每个 rel32 改写为“目标 - (位置+4)”。
- `jmpAppend(a, b)`：把链表 b 接到 a 的尾部（合并两个跳转集合）。
- `gjmpAddr(addr)`：向后跳转（目标已知，比如循环开头），直接计算位移。

用 0 作为链表结束标记要求代码偏移 0 不可能是一个 rel32 字段，所以链接器在
`.text` 开头放了一个 `int3`（step05 已做）。

**注意 `vpop`**：如果被丢弃的值是跳转链（例如语句 `a && f();`），链上的
跳转依然存在，`vpop` 必须 `gsym` 它们，否则会跳到“链表指针”所指的错误位置。
这正是本步调试时遇到的 bug，tcc 的 `vpop` 中也有同样的处理。

## 3. `&&` 与 `||`：VKind::Jmp / JmpI（tcc 的 VT_JMP / VT_JMPI）

`a && b && c`：每个操作数为假时都跳到同一个“假出口”：

```
    <a>  jcc(假) ─┐
    <b>  jcc(假) ─┤        ← genTest(true, t) 把跳转追加到同一条链
    <c>  jcc(假) ─┤
    (顺序执行到这里：结果为 1)
                  └→ 跳转目标：结果为 0
```

整个表达式的结果就是“这条跳转链”，记为 `JmpI`（跳转来的 = 0，顺序执行 = 1）；
`||` 对称地记为 `Jmp`（跳转来的 = 1）。

- 若后面接 `if`，`genTest` 发现方向一致，就把这条链**直接拼接**到 if 的
  “假”链上（`jmpAppend`）—— `if (a && b)` 不会产生任何 0/1 值。
- 若用作普通值，`load()` 生成：
  ```
      mov r, 1        ; 顺序执行（JmpI）
      jmp over
  L:  mov r, 0        ; gsym(chain)：跳转目标
  over:
  ```
- `!` 只需把 `Jmp` 与 `JmpI` 互换。

在开始 `&&`/`||` 之前调用 `saveRegs(1)`：因为右侧可能被跳过，两条路径
汇合时寄存器状态必须一致，所以先把栈中其他寄存器值都溢出到内存。

## 4. `genTest(jumpIfFalse, chain)`：所有条件测试的统一入口

对应 tcc 的 `gvtst(inv, t)`。根据栈顶类型分情况：

| 栈顶      | 处理                                                    |
|-----------|---------------------------------------------------------|
| `Cmp`     | 生成 `jcc`（需要时条件码取反）                          |
| `Jmp/JmpI`| 方向一致：拼接链表；方向相反：`jmp` + `gsym` 旧链        |
| 常量      | 恒真/恒假：要么一条 `jmp`，要么什么都不生成              |
| 其他      | `gv` + `test r,r`，然后作为 `Cmp NE` 处理               |

## 5. `?:`

两个分支各自把结果存入同一个 8 字节栈槽（`vstoreSlot`），汇合后压入一个
“公共类型”的局部左值。由于寄存器中的值总是规范化为 64 位，以公共类型从
内存读回就自然完成了类型转换。（tcc 是让两个分支把值放进同一个寄存器，
我们的寄存器分配器更简单，用栈槽更稳妥。）

## 6. 控制流语句的代码布局

```
if (c) A else B         while (c) S             do S while (c);
    <c> jcc!→L1         D:  <c> jcc!→X          D:  <S>
    <A> jmp →L2             <S> jmp D           C:  <c> jcc→D
L1: <B>                 X:                      X:
L2:

for (init; cond; inc) S
        <init>
D:      <cond> jcc! → X
        jmp → BODY
C:      <inc>  jmp D
BODY:   <S>    jmp C
X:
```

`for` 的 `inc` 在源码中先于循环体出现，单遍编译器只能先生成它再用跳转绕过去
（tcc 的 `for` 也是这样）。

`break/continue` 通过解析器中的两个指针 `breakChain_/continueChain_`
（tcc 中是 `block(bsym, csym)` 的参数）挂到当前循环的链上；
`return` 挂到函数级的 `retChain_` 上，在尾声处统一 `gsym`。

## 测试

`tests/test_control.cpp`：每个程序都分别在开启/关闭常量折叠下运行一次，
覆盖 if/else（含悬空 else）、三种循环、break/continue（含嵌套）、
`&&`/`||` 短路副作用、`!` 翻转、`?:`（含负数和嵌套）、素数计数、GCD，
以及 `break`/`continue` 在循环外的错误。

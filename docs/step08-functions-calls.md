# Step 08：函数、参数、调用约定与重定位

## 目标

```c
int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
int isOdd(int n);                       /* 原型 */
int isEven(int n) { return n == 0 ? 1 : isOdd(n - 1); }
int isOdd(int n)  { return n == 0 ? 0 : isEven(n - 1); }
int main() { return fib(10) + isEven(4); }
```

宿主程序也可以像使用 libtcc 那样取出函数地址直接调用：

```cpp
mtcc::Compiler c;
c.compileString("int add3(int a, int b, int c) { return a + b + c; }");
auto f = (int (*)(int, int, int))c.getSymbol("add3");
f(1, 20, 300); // 321
```

这要求我们生成的代码**严格遵守宿主平台的调用约定**。

## 1. 调用约定（ABI）

| | Win64 | System V (Linux/macOS) |
|---|---|---|
| 整数参数寄存器 | rcx, rdx, r8, r9 | rdi, rsi, rdx, rcx, r8, r9 |
| 其余参数 | 栈上，`[rsp+8*i]`（i 从 0 数） | 栈上，`[rsp+8*(i-6)]` |
| 影子空间 | 调用者必须预留 32 字节 | 无 |
| call 时 rsp | 16 字节对齐 | 16 字节对齐 |
| 返回值 | rax | rax |
| 调用者保存 | rax rcx rdx r8-r11 | rax rcx rdx rsi rdi r8-r11 |

`x86_64_asm.h` 中的 `kWin64 / kArgRegs` 在编译期选择平台。
我们的寄存器池 `{rax, rcx, rdx, r8, r9, r10, r11}` 全部是“调用者保存”寄存器，
所以函数本身不需要保存/恢复任何寄存器（除了 rbp）。

## 2. 被调用方：参数放在哪里（genProlog）

```
         高地址
[rbp+48] 参数 4（第 5 个）     ← 调用者放在栈上的参数
[rbp+40] 参数 3 的影子空间      ┐
[rbp+32] 参数 2 的影子空间      │ Win64：前 4 个参数在寄存器中传入，
[rbp+24] 参数 1 的影子空间      │ 序言把 rcx/rdx/r8/r9 存回影子空间
[rbp+16] 参数 0 的影子空间      ┘
[rbp+8]  返回地址
[rbp+0]  旧 rbp
[rbp-..] 局部变量 …
```

在 Win64 下，参数 i **永远**位于 `rbp+16+8*i`，于是参数就是“偏移为正数的局部变量”，
后续所有代码（赋值、取值、自增）都无需特殊处理。
System V 没有影子空间，寄存器参数存入新分配的局部槽中。

参数按 8 字节保存。读取 `int` 参数时只读低 4 字节——小端序下正好就是它的值。

## 3. 调用方：genCall（tcc 的 gfunc_call）

调用前值栈为 `[f, a0, a1, …, an-1]`：

1. `saveRegs(n+1)`：把值栈中更深处所有在寄存器里的值溢出到栈帧，
   因为被调函数会随意破坏调用者保存寄存器。
2. `sub rsp, 8*slots`：开出“出参区”（Win64 至少 4 项；项数凑成偶数以保持 16 字节对齐）。
3. 依次 `gv` 每个实参并写入出参区；写完后该值栈项就不再占用寄存器。
4. 从出参区读出前几个参数到 rcx/rdx/r8/r9（System V 是 rdi/rsi/…）。
   **先全部写内存再读回寄存器**：避免装入第 2 个参数时挤掉已装好的第 1 个参数。
5. `call rel32` + 一条 PC32 重定位；System V 还要 `mov eax, 0`（变参函数约定 al 为向量寄存器个数）。
6. `add rsp, 8*slots`，把值栈替换为返回值 `Reg(rax)`，并按返回类型做一次符号/零扩展
   （ABI 只保证 `int` 返回值的低 32 位有效，而我们要求寄存器中的值总是规范化的）。

```asm
; add(mul(x, 2), 1) 在 Win64 下的代码（简化）
sub  rsp, 32
mov  rax, [rbp-4]   ; x
mov  [rsp], rax
mov  eax, 2
mov  [rsp+8], rax
mov  rcx, [rsp]
mov  rdx, [rsp+8]
call mul            ; ← 重定位
add  rsp, 32
movsxd rax, eax
sub  rsp, 32        ; 外层调用
mov  [rsp], rax
...
```

## 4. 符号与重定位（tcc 的 put_elf_reloc / relocate_section）

生成 `call` 时被调函数可能还没定义（向前引用、互相递归），即使已经定义，
最终地址也要等到 `relocate()` 把代码拷进可执行内存才确定。所以：

- `SValue` 新增 `sym` 字段：`Const + sym` 表示“链接器符号的地址 + c”（tcc 的 `VT_CONST|VT_SYM`）。
  它在编译期未知，因此不能被常量折叠。
- `call rel32` 只写一个 0 占位，并记录 `Reloc{Text, offset, sym, PC32, -4}`。
- `Linker::relocate()`：
  1. 检查所有被引用的符号都已定义，否则报 `未定义的符号 'f'`（就是常见的链接错误）；
  2. 拷贝代码到可执行内存；
  3. 对每条 PC32 重定位写入 `S + A - P`。

为什么加数是 -4？x86 的 rel32 相对于**下一条指令**的地址，而下一条指令就在 rel32 字段
（P 处）之后 4 字节：`目标 - (P + 4) = S + (-4) - P`。ELF 的 `R_X86_64_PLT32` 也带着 -4。

## 5. 语法与语义

- `int f();` 无原型（参数未知），`int f(void);` 无参数，`int f(int, ...);` 变参。
- 原型与定义必须一致（`sameType`）；定义时以定义处的参数名为准。
- 实参按形参类型 `genCast`；无原型或变参部分做默认实参提升。
- `return;` 只能出现在 void 函数中，`return x;` 不能出现在 void 函数中。
- 函数名目前只能用于调用（函数指针不在本项目范围内）；
  `genCall` 已支持间接调用（通过 r10），为扩展留好了位置。

## 测试

`tests/test_func.cpp`：简单调用、8 个参数（跨越寄存器与栈）、嵌套调用、
调用前寄存器中的中间值、递归与互相递归、修改参数、void 函数、
宿主通过 `getSymbol` 调用编译出的函数，以及参数个数、未定义符号、重复定义、
原型冲突、return 用法等错误。

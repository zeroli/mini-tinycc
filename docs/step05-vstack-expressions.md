# Step 05：值栈 vstack 与整数表达式 —— 第一次“编译并运行”

## 目标

本步打通整条流水线，让下面的程序可以被编译成 x86-64 机器码并直接运行：

```c
int main() { return (1 + 2) * 3 - 100 % 7; }
```

新增模块：

| 文件 | 对应 tcc | 作用 |
|---|---|---|
| `codegen.h/.cpp` | tccgen.c（vpush/gv/gen_op/gen_cast） | 值栈与平台无关的代码生成 |
| `x86_64_gen.cpp` | x86_64-gen.c（load/gen_opi/gfunc_prolog） | x86-64 后端 |
| `parser.h/.cpp` | tccgen.c（unary/expr_*/block） | 递归下降语法分析 |
| `linker.h/.cpp` | tccelf.c / tccrun.c | 符号表与装入内存 |
| `compiler.h/.cpp` | libtcc.c | `compileString` / `run` 等 API |

## 核心概念：值栈 vstack

tcc 没有语法树。语法分析器每遇到一个操作数，就压入一个 **SValue**；
每遇到一个运算符，就对栈顶元素生成代码。SValue 描述的是**值在哪里**：

```cpp
struct SValue {
    TypePtr type;
    VKind kind;   // Const / Local / Reg / LLocal
    bool lval;    // 是否是“位于该地址处的内存”
    int reg;      // Reg：寄存器号
    int64_t c;    // Const：常量；Local：rbp 偏移；Reg+lval：地址偏移
    int slot;     // LLocal：保存地址的栈槽
};
```

| kind | lval=false | lval=true |
|---|---|---|
| Const | 常量 c | （第 11 步：全局变量） |
| Local | 地址 `rbp+c` | 变量 `[rbp+c]` |
| Reg | 寄存器中的值 | 内存 `[reg+c]` |
| LLocal | — | 内存 `[[rbp+slot]+c]` |

以 `return (1 + 2) * x;` 为例（x 将在下一步出现），值栈的变化是：

```
压入 Const 1          [1]
压入 Const 2          [1, 2]
genOp(+) → 常量折叠    [3]
压入 x (Local lval)   [3, x]
genOp(*)              gvAt(3) → mov eax,3 ; gvAt(x) → movsxd rcx,[rbp-4]
                      imul rax,rcx ; movsxd rax,eax
                      [Reg rax]
genReturn             值已在 rax，直接 jmp 到函数尾声
```

### gv()：延迟加载

`gv()`（get value）把栈顶装入寄存器，是整个代码生成器的枢纽。值在被压栈时
不会立刻生成任何指令；只有当运算真正需要时才调用 `gv`。这带来两个好处：

* 常量可以直接作为立即数：`x + 1` 生成 `add rax, 1`；
* 两个常量运算可以在编译期折叠：`1 + 2` 根本不生成代码（`foldConst`，即 tcc 的 `gen_opic`）。

### 寄存器分配

可分配寄存器为 `rax rcx rdx r8 r9 r10 r11`（在两种 ABI 下都是调用者保存的）。

* `getReg()` 找一个没有被任何值栈项引用的寄存器；
* 找不到时，**溢出（spill）**最靠栈底的那个寄存器 —— 它离被使用最远；
* `saveReg(r)` 把 r 存入一个新栈槽，并把所有引用 r 的值栈项改写为：
  * 值 → `Local lval`（值现在在栈槽里）；
  * 地址（lval）→ `LLocal`（地址现在在栈槽里，对应 tcc 的 `VT_LLOCAL`）。
* `gv()` 保证返回的寄存器是**独占**的：如果某个寄存器被多个值栈项共享
  （`vdup` 之后会出现），就复制到新寄存器，防止原地修改破坏另一份。

测试 `Expr.ManyLiveRegistersSpill` 用深度嵌套的右结合表达式故意耗尽寄存器。

### 特殊寄存器约束

* 除法 `idiv` 固定使用 `rdx:rax`：先溢出 rdx 的占用者，把除数装入 rcx、被除数装入 rax；
* 移位的位数必须在 `cl`：先把右操作数装入 rcx。

`loadInto(i, r)` 负责“把第 i 项强制装入寄存器 r”，必要时溢出 r 的原占用者。

### 64 位规范化

寄存器中的整数**总是**保存为按类型扩展后的 64 位值（有符号类型符号扩展，无符号类型零扩展）。
因此比较、除法、右移都可以直接用 64 位指令；只有 32 位的 `+ - * <<` 可能溢出到高位，
运算后用 `movsxd`/`mov r32,r32` 重新规范化。

### 类型转换 gen_cast

`genCast(t)` 先判断“表示是否相同”（大小和符号都相同则只改类型）；否则按原类型装入寄存器，
再根据“规范化”规则判断是否需要扩展指令。例如 `char → int` 不需要任何指令，
而 `int → unsigned int` 需要 `mov r32, r32` 清除高位。

## 函数序言与回填

```
push rbp
mov  rbp, rsp
sub  rsp, imm32     ; 先写 0，函数结束时回填真实的栈帧大小（按 16 对齐）
...
mov  eax, 0         ; 落到函数末尾时返回 0
.ret:               ; 所有 return 跳到这里
leave
ret
```

tcc 也是这样：`gfunc_prolog` 留下空位，`gfunc_epilog` 回填 `loc` 的最终值。

## 链接与运行

`Linker` 在 text 段开头放一个 `int3` 字节（使得任何跳转位移字段都不会位于偏移 0，
第 7 步的跳转链表需要这一点）。`relocate()` 把 text 段复制进 `ExecMemory`，
`Compiler::run()` 取得 `main` 的地址并以 `int(*)(int, char**)` 调用。

## 测试技巧：关闭常量折叠

因为此时还没有变量，所有表达式都是常量，会被折叠掉。为了测试真正生成的机器码，
`Compiler::setConstFolding(false)` 可以关闭折叠。`test_expr.cpp` 中的每个表达式
都在两种模式下运行，并检查结果一致。

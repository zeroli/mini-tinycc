# Step 12：结构体与联合体

## 目标

```c
struct Node { int val; struct Node *next; };
union U { int i; char c[4]; };
struct Op { char *name; int prec; } ops[] = { {"+", 1}, {"*", 2} };

int sum(struct Node *n) { int s = 0; while (n) { s += n->val; n = n->next; } return s; }

int main() {
    struct Node a = {1, 0}, b;
    b = a;                 /* 结构体赋值：内存拷贝 */
    b.next = &a;
    return sum(&b) + sizeof(union U) + ops[1].prec;
}
```

## 1. 类型：布局（layoutStruct，tcc 的 struct_layout）

step03 已经准备好了 `Type::members` 与 `layoutStruct`：

- **struct**：成员依次排列，每个成员的偏移向上对齐到它自身的对齐值；
  整体对齐 = 成员中最大的对齐；整体大小向上对齐到整体对齐。
- **union**：所有成员偏移都是 0，大小 = 最大成员的大小（再按对齐取整）。

```
struct S { char c; long l; char d; };
  c @0  [填充 7 字节]  l @8  d @16  [填充 7 字节]   sizeof = 24
```

## 2. 声明：struct_decl

`structSpec()` 处理三种写法：

| 写法 | 处理 |
|------|------|
| `struct S { ... }` | 在**当前作用域**查找标签 S：已有不完整的 S 就地补全，已完整则报“重复定义”；没有则新建 |
| `struct S`（无花括号） | 由内向外查找标签；找不到就在当前作用域声明一个**不完整类型** |
| `struct { ... }` | 匿名结构体，不登记标签 |

标签（tag）有独立的名字空间（step03 的符号表为每个作用域都准备了 `tags`），
所以 `struct S S;` 是合法的；内层块中可以重新定义同名的 `struct S` 遮蔽外层的。

**不完整类型**：`struct Node { struct Node *next; }` 中解析成员时 Node 还没有定义完，
但指针的大小已知，所以可以使用。定义结束时补全的是**同一个 `Type` 对象**，
之前创建的所有 `struct Node *` 立刻都能“看到”成员 —— tcc 中也是同一个 `Sym` 被补全。
不完整类型不能定义变量、不能求 sizeof、不能作为成员或数组元素（`isComplete()` 检查）。

## 3. 成员访问：s.m 与 p->m

结构体左值在值栈上的地址形式只有三种：`rbp + c`（局部）、`reg + c`（经指针）、
`sym + c`（全局）。访问成员只需把**成员偏移加到 c 上**，再把类型换成成员类型：

```
p.y     ; p 在 rbp-16，y 偏移 4 → 左值 rbp-12，生成 mov eax, [rbp-12]
q->y    ; q 先装入寄存器 rax（genDeref）→ 左值 rax+4，生成 mov eax, [rax+4]
g.y     ; 全局 → 左值 sym+4，生成 mov eax, [rip + g + 4]
```

所以 `r.br.x`、`a->b->c` 这样的链式访问不会产生多余的地址计算指令 ——
偏移最终都编码进了 mov 指令的位移字段。这就是 tcc `gen_op('+')` + `indir()` 的效果。

`p->m` 就是 `(*p).m`：先 `genDeref`，再走 `.` 的逻辑。
数组成员与数组变量一样，取到的是“地址值”（非左值），用在表达式中退化为指针。
若地址曾被溢出到栈上（LLocal），先把地址取回寄存器。

## 4. 结构体赋值

结构体不能放进寄存器，`a = b` 必须拷贝内存（tcc 的 vstore 中对 VT_STRUCT 调用 memmove）。
我们内联展开：

```
lea  rax, [rbp-32]     ; 源地址
lea  rcx, [rbp-16]     ; 目标地址
mov  rdx, [rax]   ; mov [rcx], rdx      ← 8 字节块
mov  edx, [rax+8] ; mov [rcx+8], edx    ← 4 字节块
...                                      ← 再 2、1 字节
```

为了保证三个寄存器（源、目标、临时）互不挤占，拷贝前先 `saveRegs(2)`。
赋值表达式的结果是目标左值本身，所以 `c = b = a` 可以工作。
两侧必须是**同一个**结构体类型（结构体按身份比较，不同标签即使成员相同也不兼容）。

## 5. 初始化器

在 step11 的 `initializer()` 中增加结构体分支：

- `{ e0, e1, ... }`：按成员顺序递归初始化（目标偏移 = 起始偏移 + 成员偏移）；
  联合体只初始化第一个成员；缺少的成员为 0（局部变量会先整体清零）。
- 局部变量也可以用另一个结构体初始化：`struct P b = a;` 就是一次结构体赋值。
- 结构体数组 `struct Op ops[] = {{"+", 1}, ...}` 由已有的数组逻辑与结构体逻辑组合而成，
  长度同样由 `countArrayInit` 数出。

## 6. 限制

- 不支持按值传递或返回结构体（Win64 与 System V 对此的规则相当复杂），请使用指针；
- 不支持位域（bit-field）、匿名成员、柔性数组成员；
- 不支持花括号省略与指定初始化器（`.x = 1`）。

## 测试

`tests/test_struct.cpp`：布局与 sizeof（含填充、嵌套、联合体）、成员读写与复合赋值、
嵌套结构体与数组成员、结构体数组与指针遍历、联合体共享内存、链表、不完整类型的前向声明、
结构体赋值（含非 8 字节倍数大小与链式赋值）、各种初始化器、标签作用域与匿名结构体，以及错误。

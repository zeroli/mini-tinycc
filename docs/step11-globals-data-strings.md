# Step 11：全局变量、data 段、字符串字面量与初始化器

## 目标

```c
int counter;                         /* 零初始化 */
int table[] = {1, 2, 3, 4};          /* 长度由初始化器决定 */
int *mid = &table[2];                /* 地址常量：链接时才知道 */
char *names[] = {"zero", "one"};     /* 字符串字面量放进 data 段 */
static int hidden = 7;               /* 内部链接 */

int next(void) { static int n = 10; return n++; }

int main() {
    char buf[] = "tcc";              /* 局部数组初始化 */
    int a[4] = {1, 2};               /* 其余元素为 0 */
    return *mid + names[1][0] + next() + buf[0] + a[3];
}
```

## 1. data 段与链接器

tcc 用 `data_section` 存放已初始化的全局数据，`bss_section` 存放零初始化的数据。
我们直接在内存中运行，不需要节省文件体积，所以只用一个 `data` 段：

- `Linker::data`：与 `text` 一样是一个 `Section`；`SecKind::Data` 标明符号属于它。
- `relocate()` 的内存布局：

  ```
  +--------+-----------+--------+
  | text   | 填充到 16 | data   |
  +--------+-----------+--------+
  ^ base               ^ base + dataBase_
  ```

  符号地址 = `base + 段基址 + 符号偏移`；重定位位置也按它所在的段计算。
- 全局符号与局部符号：`addSymbol(name)` 按名查找/创建（可以被其他翻译单元引用）；
  `addLocalSymbol(name)` 创建一个**不进入名字索引**的符号，对应 ELF 的 `STB_LOCAL`。
  字符串字面量、`static` 变量和 `static` 函数都用局部符号，所以两个翻译单元中的
  `static int hidden` 互不冲突。

## 2. 访问全局变量：RIP 相对寻址

全局变量在值栈上表示为 **`Const + sym` 的左值**（step08 中 `Const + sym` 非左值表示
“符号的地址”；加上 lval 就表示“位于该地址的变量”）。这与 tcc 中
`VT_CONST | VT_SYM | VT_LVAL` 完全一致。

x86-64 提供 RIP 相对寻址 `[rip + disp32]`（ModRM 的 mod=00, rm=101），
地址相对于下一条指令的起点。我们在编码器中引入伪寄存器 `RIP = 16`：
当它作为内存操作数的基址时，`modrmMem` 生成 RIP 相对形式并记下 disp32 的位置
`ripDispPos()`。于是 load/store/lea 都自动支持全局变量：

```
mov eax, [rip + g]      ; load：  PC32 重定位，加数 = c - 4
mov [rip + g], ecx      ; store： 同上
lea rax, [rip + g]      ; 取地址（step08 已有）
```

加数为什么是 `c - 4`：PC32 写入 `S + A - P`，P 是 disp32 字段的地址，
而 CPU 计算的基准是“下一条指令” = P + 4（这些指令中 disp32 都在最后）。

`&g` 只需去掉 lval 标志，`*&g`、`g[i]`、`p = arr + 1` 等都复用已有逻辑。

## 3. 字符串字面量

词法分析器已经把转义序列处理好（`Token::sval`）。语法分析器：

1. 把相邻的字符串拼接起来（`"ab" "cd"` → `"abcd"`，C 的翻译阶段 6）；
2. 在 data 段中分配 `长度+1` 字节，写入内容（末尾自然是 0）；
3. 创建一个局部符号 `.L.str` 指向它；
4. 压入值 `Const + sym`，类型 `char[N+1]`，非左值 —— 与数组变量一样，
   用在表达式中时退化为 `char*`，而 `sizeof("abc")` 得到 4。

tcc 把字符串放在只读段，我们的 data 段是可写的（修改字符串字面量在 C 中是未定义行为）。

## 4. 文件作用域的声明

`parseTranslationUnit` 改为通用的“外部声明”：

```
声明说明符  声明符 [= 初始化器] [, 声明符 ...] ;
声明说明符  声明符(参数) { 函数体 }
```

| 写法 | 含义 |
|------|------|
| `int x;` | 暂定定义：分配并清零 |
| `int x = 1;` | 定义；若之前有暂定定义，就在已分配的位置写入初始值 |
| `extern int x;` | 只声明，不分配；可以由后文或另一个翻译单元定义 |
| `static int x;` | 内部链接（局部符号） |
| `extern int a[]; int a[3];` | 允许后来的声明补全数组长度 |

同一变量初始化两次、类型冲突、在另一个翻译单元中重复定义，都会报错；
被引用却始终没有定义的 extern 变量在 `relocate()` 时报“未定义的符号”。

## 5. 初始化器（tcc 的 decl_initializer）

`initializer(type, 目标)` 递归处理：

- **数组**：`{ e0, e1, ... }` 逐个元素递归，元素地址 = 起始偏移 + i × 元素大小；
  元素太多报错，不足的保持为 0。`char` 数组还可以用字符串初始化。
- **标量**：一个赋值表达式（也允许 `int x = {1};`）。

“目标”有两种：

| 目标 | 做法 |
|------|------|
| 局部变量（rbp 偏移） | 数组先用 `genZeroLocal` 整体清零，然后每个标量元素就是一次普通赋值：`vpushLocal` + `assignExpr` + `vstore`，所以可以用任意表达式 |
| 全局/静态变量（data 偏移） | 值必须在编译期确定：强制打开常量折叠求值，结果必须是 `Const`（非左值）。普通常量直接写进 data 的字节；`Const + sym`（`&x`、`arr + 2`、`"abc"`）则在 data 段记一条 **Abs64 重定位**，装入时由链接器填写绝对地址 |

`int y = x;`（x 是全局变量）得到的是 `Const+sym` **左值**，不是常量，报错；
`int y = x + 1;` 需要生成代码，而文件作用域不允许生成代码，同样报错。

### 长度未知的数组

`int a[] = {1, 2, 3}` 必须先知道长度才能分配存储。tcc 的做法是先“试分析”一遍初始化器；
我们利用 step10 的向前看缓冲区（`peekAt(n)`），在不消耗 token 的情况下扫描到配对的 `}`，
数出顶层逗号分隔的元素个数（`countArrayInit`）。字符串则把相邻字符串的长度加起来再加 1。

## 6. static 与 extern 局部变量

- `static int n = 10;`（块内）：名字只在块内可见，存储却在 data 段（局部符号），
  初始化只在编译期做一次，所以值能在多次调用之间保留。
- `extern int g;`（块内）：在当前作用域引入一个指向全局符号 `g` 的名字。

符号表中这两种变量都带 `isGlobal = true`，`pushIdent` 据此压入 `vpushGlobal`。

## 7. 其他

- `const`/`volatile` 现在会被接受（包括 `char *const p`），但不做任何检查。
- `sizeof` 的快照/回滚现在也会回滚 data 段（`sizeof("abc")` 不留下字符串）。
- 宿主程序可以通过 `Compiler::getSymbol("counter")` 直接读写 JIT 程序的全局变量。

暂不支持：花括号省略（`int m[2][2] = {1, 2, 3, 4}`）、指定初始化器（`[2] = x`）、
结构体初始化（step12 之后）。

## 测试

`tests/test_globals.cpp`：全局标量/数组/指针、暂定定义与 extern、地址常量初始化、
字符串字面量（拼接、转义、sizeof）、局部数组与字符串初始化、static 局部变量、
同名 static 变量互不干扰、宿主读写全局变量、多翻译单元链接，以及各种错误。

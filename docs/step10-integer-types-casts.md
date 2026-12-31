# Step 10：完整的整数类型与类型转换

## 目标

```c
unsigned char wrap(unsigned char c) { return c + 1; }   /* wrap(255) == 0 */
int main() {
    long big = 1L << 40;
    int x = -1;
    return (unsigned short)x + (-1 < 0u) + (int)(big >> 38);
}
```

## 1. 声明说明符的组合（tcc 的 parse_btype）

C 允许类型关键字以任意顺序组合：`unsigned long int`、`long unsigned`、`short int`、
`signed char`、`long long`……`declSpec()` 先统计每个关键字的出现次数，
最后统一判定：

| 关键字组合 | 类型 | 大小 |
|-----------|------|------|
| `char` / `signed char` | char（x86 上普通 char 有符号） | 1 |
| `unsigned char` | unsigned char | 1 |
| `short` / `short int` / `signed short` | short | 2 |
| `int` / `signed` | int | 4 |
| `unsigned` / `unsigned int` | unsigned int | 4 |
| `long` / `long int` / `long long` | long | 8 |
| `unsigned long` / `unsigned long long` | unsigned long | 8 |

非法组合（`signed unsigned`、`short long`、`long long long`……）报错。

> 注：Win64 的 `long` 其实是 32 位（LLP64），我们统一采用 LP64 的 64 位 `long`，
> 与 Linux 上的 tcc 一致。这不影响与宿主的互操作，因为接口只用 int 与指针。

## 2. 寄存器中的值总是“规范化”的

这是整个后端的关键约定（step05 引入）：任何类型的值装入寄存器后，
都按其类型**符号扩展或零扩展到 64 位**。于是：

- 读取 `char` 内存：`movsx rax, byte [..]`；`unsigned char`：`movzx`。
- 写入 `char` 内存：只写低 8 位，截断是“免费”的。
- `int` 的加、减、乘、左移可能把结果“溢出”到高 32 位，运算后用 `movsxd` 重新规范化。
- 比较、除法直接使用 64 位指令，结果自然正确（两侧都是规范化的值）。
- 调用外部函数返回后，按返回类型扩展一次（ABI 不保证高位）。

## 3. 类型转换 genCast（tcc 的 gen_cast）

在“规范化”约定下，大部分转换不需要任何指令：

| 情况 | 处理 |
|------|------|
| 常量 | 编译期截断/扩展（`normalizeConst`） |
| 大小与符号都相同（如 int ↔ int，指针 ↔ 指针） | 只改类型 |
| 目标是 8 字节（long、指针） | 原值已是规范化的 64 位数，无需指令 |
| 扩宽且不是“有符号 → 无符号” | 无需指令（如 char → int、unsigned short → int） |
| 其他（截断，或有符号 → 更宽的无符号） | 一条 `movsx`/`movzx`/`mov r32,r32` |

举例：`(unsigned short)-1`：寄存器中为 0xFFFF…FF，`movzx eax, ax` 得到 65535。

## 4. 强制类型转换语法与向前看

`(int)x` 与 `(x)` 都以 `(` 开头，必须多看一个 token 才能区分。
解析器新增了一个向前看缓冲区 `peek()`：若 `(` 之后是类型关键字，就按类型转换处理。
（以后加入 typedef 时，`isTypeToken` 还需要查符号表——这正是 C 语法“上下文相关”的地方。）

转换的结果不是左值：若转换后仍带着 lval（大小与符号相同时只改了类型），
就 `gv()` 一次，使 `(int)x = 1` 报错。`(void)x` 直接丢弃值。

## 5. 整数提升与寻常算术转换

二元运算在 `genOp` 中统一处理（step05 已实现，本步才真正用上）：

1. `char`/`short`（无论有无符号）先提升为 `int`；
2. 若两侧类型不同，转为“更大”的那个；同样大小时无符号胜出。

因此 `unsigned char a = 250, b = 10; a + b` 等于 260，而 `-1 < 0u` 为假。

## 测试

`tests/test_inttypes.cpp`：各类型 sizeof、char/short 的截断与符号扩展、
字符数组、64 位 long 运算、无符号比较/除法/移位、各种强制转换（含指针 ↔ 整数、
用 `char*` 观察小端字节序）、小整数类型的参数与返回值、非法类型组合。

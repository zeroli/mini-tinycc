# Step 14：调用宿主函数 —— 外部符号、跳板（PLT）与变参调用

## 目标

```c
int sprintf(char *buf, const char *fmt, ...);
int strcmp(const char *a, const char *b);
void *malloc(unsigned long n);

int main() {
    char buf[64];
    sprintf(buf, "%d %s %lld", 42, "hi", 1L << 40);   /* 调用 C 运行库 */
    return strcmp(buf, "42 hi 1099511627776");
}
```

以及从 C++ 中把宿主函数“借给”被编译的程序（libtcc 的 `tcc_add_symbol`）：

```cpp
static long long hostAdd(long long a, long long b) { return a + b; }

mtcc::Compiler c;
c.addSymbol("add", reinterpret_cast<void*>(&hostAdd));
c.compileString("long add(long a, long b); int main() { return add(1, 2); }");
c.run();   // 3
```

## 1. 外部符号从哪里来：tcc -run 的做法

`tcc -run` 编译的程序调用 `printf` 时，printf 并不是 tcc 编译的，而是**宿主进程（tcc 自己）里已经加载的 C 运行库**：

| 平台 | tcc 的做法 | 本项目（`host_symbols.cpp`） |
|------|-----------|------------------------------|
| Linux | `dlsym(RTLD_DEFAULT, name)`：在进程已加载的所有共享库中查找 | 同左 |
| Windows | 链接 `msvcrt.dll`，用 `GetProcAddress` 查找 | 默认加载 `msvcrt.dll` 与 `kernel32.dll` |

`Compiler::addLibrary("xxx.dll")` 可以再加载其他库（对应 `tcc_add_library`）。

## 2. 链接器：绝对地址符号

链接器符号新增一种“段”：`SecKind::Abs`（ELF 的 `SHN_ABS`），表示地址在编译器之外已经确定。
符号有两个来源：

1. **用户注册**：`Compiler::addSymbol(name, addr)` 立即把符号定义为 Abs。
   之后程序中再定义同名函数/变量会报“重复定义”；它也优先于 C 库中的同名函数。
2. **自动解析**：`relocate()` 的第一步 `resolveUndefined()` 遍历重定位，
   对每个被引用但未定义的**全局**符号到宿主中查找；找不到才报“未定义的符号”。
   局部符号（static 函数等）不参与按名查找。

## 3. 跳板（PLT）：call rel32 够不着怎么办

我们生成的 `call` 是 `E8 rel32`，只能跳到 ±2GB 以内。而 `VirtualAlloc`/`mmap` 给我们的内存
与 msvcrt.dll/libc.so 之间的距离往往远超 2GB（64 位 Windows 上系统 DLL 通常在 `0x7FF8...` 附近）。

解决办法与 ELF 动态链接完全一样 —— **过程链接表（PLT）**：在我们自己的内存里（离代码很近）
为每个被调用的外部函数放一个小跳板，跳板再用 64 位绝对地址间接跳转：

```
内存布局:  [ text | 填充 | data | 填充 | plt ]

call plt_printf               ; E8 rel32 —— 跳到近处的跳板
...
plt_printf:
    jmp qword ptr [rip+0]     ; FF 25 00 00 00 00
    dq  0x00007FF8xxxxxxxx    ; printf 的真实地址，紧跟在指令后面
```

`jmp [rip+0]` 读取的正是紧跟其后的 8 个字节。每项 16 字节（14 字节 + 对齐填充）。

**如何知道一条 PC32 重定位属于 call？** 看 rel32 前面那个字节：`call` 的操作码是 `E8`；
而访问全局变量的 RIP 相对指令，rel32 前面是 ModRM 字节（`mod=00 rm=101`，形如 `xx000101`），
不可能等于 `E8`。所以 `isCallSite()` 只需检查一个字节。

tcc 中对应的是 `R_X86_64_PLT32` 重定位与 `build_got_entries`/`put_got_entry` 生成的 PLT/GOT。

## 4. 宿主变量

跳板只对“跳转”有效。若程序用 `extern int x;` 访问一个注册进来的**宿主变量**，
`mov eax, [rip+x]` 需要真正的 32 位位移；距离超过 2GB 时我们报错：

```
宿主变量 'x' 距离太远，无法用 32 位 RIP 相对寻址访问（请改用指针）
```

tcc 用 GOT（全局偏移表）解决：先从 GOT 中取出变量地址，再间接访问。本项目没有实现 GOT，
需要共享数据时请让宿主函数返回指针，或把指针作为参数传给程序中的函数。

反方向则没有限制：宿主可以通过 `getSymbol()` 拿到程序中的函数或变量地址，直接调用或读写。

## 5. 变参调用

step08 中 `genCall` 已经按统一的方式传递所有参数（先写入出参区，再把前 4 个读入寄存器），
所以调用变参函数不需要额外工作，只需注意：

- **默认实参提升**：`...` 部分的实参没有形参类型可转换，按 C 规则把 char/short 提升为 int
  （浮点数提升为 double —— 本项目不支持浮点）。
- **Win64**：变参与普通参数的传递方式完全相同（浮点参数要同时放进整数寄存器，我们没有浮点）。
- **System V**：调用变参函数前 `al` 必须等于使用的向量寄存器个数，我们总是 `mov eax, 0`。

注意 Windows 上 C 库中的 `long` 是 32 位，而本项目的 `long` 是 64 位：
打印 64 位整数请使用 `%lld`。

## 6. 还没有头文件

预处理器要到 step15 才实现，所以目前要在程序中手写库函数原型（见上面的例子）。

## 测试

`tests/test_host.cpp`：调用 strlen/strcmp/atoi/malloc/free/memset/memcpy；sprintf 的各种格式、
超过 4 个参数（栈传参）、`%lld` 与 char 实参提升；`addSymbol` 注册 6 参数宿主函数与 void 函数、
`getSymbol` 取回宿主符号、用户符号优先于 C 库；宿主调用程序中的函数并读取其全局变量；
未定义符号、static 函数不在宿主中查找、与宿主符号重复定义等错误。

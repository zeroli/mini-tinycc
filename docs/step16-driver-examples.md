# step16：命令行驱动与示例程序（总结）

## 目标

前面 15 步实现的都是"库"（相当于 libtcc），只能在 C++ 中调用。本步补上最后一块：

- **命令行驱动** `minitcc`（对应 tcc 的 `tcc.c` 与 `libtcc.c` 中的 `tcc_parse_args`）；
- **examples/** 目录：几个完整的 C 程序，覆盖前面所有步骤的特性；
- 对整个项目做一次回顾，给出推荐的阅读顺序。

## 1. 用法

```text
minitcc [选项] -run file.c [程序参数...]   编译并直接运行 file.c 的 main
minitcc [选项] -E file.c [-o out.i]       只做预处理，输出结果

  -I dir            添加头文件搜索路径
  -D name[=value]   定义宏
  -U name           取消宏定义
  -O0               关闭常量折叠（便于观察生成的代码）
  -v / -h           版本 / 帮助
```

例如：

```powershell
.\build\minitcc.exe -run examples\hello.c 你好 world
.\build\minitcc.exe -run examples\calc.c "2 * (3 + 4) - 10 / 3"
.\build\minitcc.exe -DVERSION=2 -run examples\macros.c
.\build\minitcc.exe -E examples\macros.c
```

与 tcc 一样：

- `-run` 模式下，**源文件之后的所有参数**都原样传给被运行程序，`argv[0]` 是源文件名，
  `argv[argc]` 为 `NULL`；
- `main` 的返回值就是 `minitcc` 进程的退出码。

我们不能生成 `.exe`/ELF 文件（tcc 的 `tccpe.c`/`tccelf.c` 输出部分没有实现），
所以必须指定 `-run` 或 `-E`；`-o` 只用于 `-E` 的输出文件。

## 2. 代码结构

| 文件 | 内容 |
|------|------|
| `src/driver.h/.cpp` | `parseArgs`、`formatDiagnostic`、`runDriver`，属于核心库 |
| `src/main.cpp` | 只有几行：设置控制台为 UTF-8，调用 `runDriver` |
| `src/compiler.cpp` | `run()` 在 `main` 返回后调用宿主的 `fflush(NULL)` |
| `src/linker.h` | 新增 `hostSymbol()`，在宿主运行库中查找符号 |
| `examples/*.c` | 示例程序 |
| `tests/test_driver.cpp` | 单元测试 |

把驱动逻辑放进核心库而不是 `main.cpp`，是为了让单元测试直接调用 `runDriver()`，
把 `std::ostringstream` 当作输出，不必启动子进程再去解析输出。

### 参数解析

`parseArgs` 逐个扫描参数，`-I/-D/-U/-o` 同时支持 `-Ifoo` 与 `-I foo` 两种写法。
`-run` 模式下一旦遇到源文件就停止解析，余下参数全部归被运行程序所有。
参数错误同样抛出 `CompileError`，由 `runDriver` 统一打印，退出码为 1。

### 带源码行的诊断

`CompileError` 中只有文件名、行号和列号。驱动根据文件名重新读出那一行，打印成
GCC/Clang 的样子：

```text
bad.c:2:13: 错误: 此处需要表达式
    2 |   return 1 +;
      |             ^
```

光标前的填充字符中，制表符原样保留，其它字符换成空格，这样无论编辑器把 Tab
显示成几格，`^` 都能对准。（列号按字节计算，出错行中有中文时 `^` 会偏右，这是已知的简化。）

tcc 本身只输出第一行 `file:line: error: ...`，这里多做一点是为了学习时更方便定位。

### 为什么要在 main 返回后 fflush(NULL)

被编译的程序调用的 `printf` 是 step14 中从宿主 C 运行库（Windows 上是 `msvcrt.dll`）
找到的。它的 stdio 缓冲区与 `minitcc.exe` 自己的 C++ 运行库**不是同一个**。
当输出重定向到文件或管道时，stdio 是全缓冲的；如果不主动刷新，输出可能丢失，
或者和编译器自己的输出顺序错乱。

tcc 的做法是 `tcc_run()` 返回后直接调用 `exit()`，由 C 运行库在退出时刷新。
我们改为在 `Compiler::run()` 中通过 `linker_.hostSymbol("fflush")` 找到宿主的
`fflush` 并以 `NULL` 调用，效果相同，同时调用方（例如单元测试）还能继续运行。

## 3. 示例程序

| 文件 | 展示的特性 |
|------|------------|
| `hello.c` | `printf`、`argc/argv` |
| `fib.c` | 递归、`long long`、`%lld`（Windows 上 `long` 是 32 位） |
| `sieve.c` | `#define`、`malloc/memset/free`、数组下标 |
| `list.c` | `typedef struct`、指向指针的指针、`sizeof`、`NULL` |
| `queens.c` | 全局数组、回溯、位运算、`putchar` |
| `calc.c` | `enum`、`switch` 多个 `case` 合并、`<ctype.h>`、前向声明与递归下降 |
| `macros.c` | 函数宏、`#`、`##`、`__VA_ARGS__`、`__FILE__/__LINE__`、`#if defined` |

单元测试 `Driver.ExamplesCompile` 会编译并链接 `examples/` 下的每个 `.c` 文件，
保证示例不会随代码改动而失效。

## 4. 测试

`tests/test_driver.cpp`：

- `ParseArgs` / `ParseArgsErrors`：各种选项写法与错误；
- `FormatDiagnostic`：光标对齐、制表符、无位置的错误；
- `RunAndPreprocess`：用临时文件走完 `-run`（检查退出码、`argv`、`-D`）、
  `-E`（输出到流和 `-o` 文件）、编译错误的诊断输出、未知选项与帮助；
- `ExamplesCompile`：所有示例都能编译链接。

## 5. 项目回顾

### 规模

| 模块 | 文件 | 行数（约） | 对应 tcc |
|------|------|-----------:|----------|
| 诊断、源文件 | `diag`、`source` | 140 | `libtcc.c` 中的 `tcc_error` |
| 词法分析 | `lexer`、`token` | 450 | `tccpp.c` 前半 |
| 预处理器 | `preprocessor` | 750 | `tccpp.c` 后半 |
| 类型与符号表 | `types`、`symtab` | 380 | `tccgen.c`、`tcc.h` |
| 语法分析 | `parser` | 1500 | `tccgen.c` |
| 值栈与代码生成 | `codegen` | 880 | `tccgen.c` 的 `gv/gen_op/vstore` |
| x86-64 后端 | `x86_64_gen`、`x86_64_asm` | 720 | `x86_64-gen.c` |
| 链接与运行 | `linker`、`section`、`jit_memory`、`host_symbols` | 480 | `tccelf.c`、`tccrun.c` |
| 对外接口与驱动 | `compiler`、`driver`、`main` | 340 | `libtcc.c`、`tcc.c` |

核心代码约 5700 行，测试约 2000 行。tcc 本身（含多个后端、ELF/PE 输出、
内联汇编、浮点）约 8 万行，但最核心的 `tccpp.c + tccgen.c + x86_64-gen.c`
与本项目的结构一一对应。

### 推荐阅读顺序

1. **step00**：整体架构，先建立"没有 AST、边分析边生成"的整体印象。
2. **step04 → step05**：先看指令编码器，再看值栈。step05 是全项目最关键的一步，
   理解 `SValue` 的几种"位置"（常量、局部变量、寄存器、标志位、跳转链）
   与 `gv()` 的延迟装入，后面的内容都是在它上面扩展。
3. **step07**：条件码值与跳转链表，`&&`/`||` 的实现非常精巧。
4. **step08**：函数序言回填与调用约定。
5. **step11、step14**：段、符号、重定位与 PLT，这是"编译器"和"链接器"的接口。
6. **step15**：预处理器相对独立，可以单独阅读。

每一步都可以 `git checkout stepNN` 查看当时的代码，并配合
`git diff stepMM stepNN` 只看这一步的变化。

### 刻意没有实现的部分

| 特性 | 原因 / 实现思路 |
|------|----------------|
| 浮点数 | 需要 XMM 寄存器分配与另一套调用约定规则，tcc 中约占后端的一半 |
| 结构体按值传递/返回 | Win64 与 SysV 的规则差别很大（SysV 要按字段分类） |
| 函数指针 | 需要扩展类型系统和间接调用 `call *reg`，可作为练习 |
| 位域、指定初始化器 | 主要是解析与读写掩码，原理上不难 |
| 生成可执行文件 | 需要写出 PE/ELF 文件头、导入表/动态段（tcc 的 `tccpe.c`/`tccelf.c`） |
| 寄存器分配 | 只用简单的"溢出最底部寄存器"策略（`getReg/saveReg`，对应 tcc 的 `get_reg/save_reg`），没有做活跃性分析 |

这些都是很好的扩展练习：在现有的 vstack 框架下，大部分只需要在
`CodeGen` 与 `X86Gen` 中增加新的值种类和指令。（寄存器分配一行不是"未实现"，
而是刻意保持简单，与 tcc 一样不做全局优化。）

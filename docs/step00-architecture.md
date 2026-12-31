# Step 00：总体规划与架构设计

## 1. 我们要做什么

mini-tinycc 是 TinyCC（下文简称 tcc）的“教学版复刻”。它实现一个 C 语言子集，
直接生成 x86-64 机器码，并像 `tcc -run` 那样在内存中执行。

我们刻意保留 tcc 最有代表性的几个设计：

| tcc 的设计 | 含义 | mini-tinycc 中的位置 |
|---|---|---|
| 单遍编译 | 词法→语法→代码生成在一次扫描中完成，没有 AST | `parser.cpp` 直接调用代码生成 |
| 值栈 vstack / SValue | 表达式的“操作数栈”，记录每个值在哪（常量/栈帧/寄存器/标志位…） | `codegen.h/.cpp` |
| 延迟加载 (gv) | 值只有在真正需要时才装入寄存器，从而产生较好的代码 | `CodeGen::gv()` |
| 条件码值 VT_CMP、跳转链 VT_JMP | 比较结果先留在 CPU 标志位里，`&&`/`||` 用跳转链表实现 | `CodeGen::genTest()` |
| 跳转回填链表 | 未知目标的跳转用“写在指令里的链表”串起来，确定目标后统一回填 | `X86Gen::gsym()` |
| 函数序言回填 | 栈帧大小在函数结束时才知道，回头修改 `sub rsp, N` | `X86Gen::prolog/epilog` |
| 段 + 符号 + 重定位 | 迷你版 ELF 模型：text/data 段、符号表、重定位表 | `linker.h/.cpp` |
| tcc -run | 把段拷贝到可执行内存并直接运行 | `jit_memory.cpp`、`Compiler::run()` |
| libtcc API | `tcc_compile_string`、`tcc_add_symbol`、`tcc_relocate`、`tcc_get_symbol` | `compiler.h` |
| 内置预处理器 | 预处理器与词法分析器紧密结合，按需产生 token | `preprocessor.cpp` |

## 2. 模块划分（与 tcc 源文件对照）

```
            ┌──────────────┐
 源文件 ──▶ │ Lexer        │  词法分析：字符流 → Token          (tccpp.c 前半)
            └──────┬───────┘
                   ▼
            ┌──────────────┐
            │ Preprocessor │  #include/#define/#if，宏展开     (tccpp.c 后半)
            └──────┬───────┘
                   ▼  next()
            ┌──────────────┐  类型 Type、符号表 SymbolTable    (tccgen.c 声明部分)
            │ Parser       │  递归下降，一边分析一边调用 ↓     (tccgen.c)
            └──────┬───────┘
                   ▼  vpush / genOp / vstore / genTest ...
            ┌──────────────┐
            │ CodeGen      │  值栈 + 平台无关的代码生成逻辑    (tccgen.c 的 gv/gen_op)
            └──────┬───────┘
                   ▼  load / store / genOpInt / call ...
            ┌──────────────┐
            │ X86Gen       │  x86-64 后端：调用约定、跳转      (x86_64-gen.c)
            └──────┬───────┘
                   ▼  字节
            ┌──────────────┐
            │ X86Asm       │  x86-64 指令编码器                 (x86_64-gen.c 的 o()/oad())
            └──────┬───────┘
                   ▼
            ┌──────────────┐
            │ Linker       │  段、符号、重定位、PLT             (tccelf.c)
            └──────┬───────┘
                   ▼
            ┌──────────────┐
            │ JitMemory    │  可执行内存，运行 main             (tccrun.c)
            └──────────────┘
```

`Compiler` 类把上面这些组装起来，提供类似 libtcc 的 API（libtcc.c）；
`main.cpp` 是命令行驱动（tcc.c）。

## 3. 关键设计决定

1. **目标平台**：x86-64。调用约定根据宿主自动选择：Windows 上用 Win64 ABI
   （参数寄存器 rcx/rdx/r8/r9 + 32 字节影子空间），其他平台用 System V ABI
   （rdi/rsi/rdx/rcx/r8/r9）。因为生成的代码直接在本进程内运行，
   它可以和宿主的 C 函数（如 `printf`）互相调用。
2. **所有整数值在寄存器中都是 64 位**：装入寄存器时按类型做符号/零扩展，
   32 位运算结果再规范化一次，这样比较、除法、移位都可以统一使用 64 位指令。
3. **错误处理**：tcc 用 `longjmp` 退出，我们用 C++ 异常 `CompileError`。
4. **不依赖第三方库**：单元测试使用自带的迷你测试框架 `tests/test_framework.h`。
5. **支持的 C 子集**（逐步加入）：`char/short/int/long/unsigned`、指针、数组、
   `struct/union`、`typedef/enum`、全部整数运算符、`if/while/do/for/switch/break/continue`、
   函数与递归、全局变量与初始化器、字符串字面量、调用宿主 C 函数（含可变参数）、
   预处理器（`#include/#define/#if` 等）。
   不支持：浮点数、按值传递/返回结构体、函数指针、位域、`goto` 等（文档中会说明原因）。

## 4. 步骤规划

| 标签 | 内容 |
|---|---|
| step00 | 工程骨架、测试框架、架构文档（本文） |
| step01 | 源码位置与诊断（`SourceLoc`、`CompileError`） |
| step02 | 词法分析器 Lexer |
| step03 | 类型系统与符号表 |
| step04 | x86-64 指令编码器、段 Section、可执行内存 |
| step05 | 值栈 vstack 与整数表达式，第一次“编译并运行” |
| step06 | 局部变量、赋值与自增自减 |
| step07 | 比较、条件码值与控制流语句 |
| step08 | 函数定义、调用约定、调用重定位 |
| step09 | 指针、数组与 `sizeof` |
| step10 | 更多整数类型与类型转换 |
| step11 | 全局变量、字符串字面量、初始化器 |
| step12 | 结构体与联合体 |
| step13 | `typedef`、`enum`、`switch` 与 `goto` |
| step14 | 调用宿主函数：符号解析与 PLT |
| step15 | 预处理器 |
| step16 | 命令行驱动与示例程序 |

## 5. 本步内容

* `CMakeLists.txt`：`minitcc_core` 静态库（相当于 libtcc）、`minitcc` 可执行程序、`unit_tests` 测试程序。
* `tests/test_framework.h`：`TEST` / `EXPECT_*` 宏，测试自动注册。
* `tests/test_main.cpp`：执行所有测试，可传入过滤子串，例如 `unit_tests Lexer`。

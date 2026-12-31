# mini-tinycc

一个用 C++17 编写的、模仿 [TinyCC (tcc)](https://bellard.org/tcc/) 架构的迷你 C 编译器，
目标是**学习**一个现代“小而快”的 C 编译器是如何一步步搭建起来的。

与 tcc 一样，mini-tinycc 是一个**单遍（one-pass）编译器**：

* 语法分析器一边分析源代码，一边通过**值栈（vstack）**直接生成 **x86-64 机器码**，
  中间没有 AST、没有 IR；
* 生成的代码与数据放在内存中的“段（section）”里，由一个迷你链接器完成重定位；
* 最后像 `tcc -run` 一样，把代码拷贝进可执行内存，直接跳转执行。

## 构建与测试

```powershell
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure   # 或直接运行 build/unit_tests
```

## 使用

```powershell
.\build\minitcc.exe -run examples\hello.c a b          # 编译并直接运行（参数传给 main）
.\build\minitcc.exe -run examples\calc.c "1 + 2 * 3"
.\build\minitcc.exe -DVERSION=2 -I mydir -run prog.c    # -D / -U / -I
.\build\minitcc.exe -E examples\macros.c                 # 只做预处理
```

`examples/` 下有斐波那契、素数筛、链表、八皇后、表达式计算器、宏演示等示例。
被编译的程序可以 `#include <stdio.h>` 等自带的精简头文件（`include/`），
函数在运行时从宿主 C 运行库（Windows 上是 msvcrt.dll）中解析。

也可以把编译器当作库使用（与 libtcc 类似）：

```cpp
mtcc::Compiler c;
c.compileString("int add(int a, int b) { return a + b; }");
auto add = reinterpret_cast<int (*)(int, int)>(c.getSymbol("add"));
int r = add(1, 2); // 3
```

支持的 C 子集：整数类型、指针、数组、`struct/union`、`typedef/enum`、全部控制语句
（含 `switch/goto`）、全局变量与初始化器、可变参数宿主函数调用、预处理器（宏、条件编译、`#include`）。
不支持浮点数、函数指针、结构体按值传递等，详见
[docs/step16-driver-examples.md](docs/step16-driver-examples.md)。

## 学习路线

每一步都是一个独立的 git 提交，并打上 `stepNN` 标签，对应 `docs/` 下的一篇中文文档：

```powershell
git tag                 # 查看所有步骤
git checkout step05     # 切换到第 5 步，查看当时的代码
```

总体设计请先阅读 [docs/step00-architecture.md](docs/step00-architecture.md)，
推荐的阅读顺序与项目回顾见 [docs/step16-driver-examples.md](docs/step16-driver-examples.md)。

| 标签 | 内容 | 文档 |
|---|---|---|
| step00 | 工程骨架、测试框架、架构设计 | [step00](docs/step00-architecture.md) |
| step01 | 源码位置与诊断 | [step01](docs/step01-diagnostics.md) |
| step02 | 词法分析器 | [step02](docs/step02-lexer.md) |
| step03 | 类型系统与符号表 | [step03](docs/step03-types-symtab.md) |
| step04 | x86-64 指令编码、段、可执行内存 | [step04](docs/step04-x86-asm-jit.md) |
| step05 | 值栈 vstack 与整数表达式 | [step05](docs/step05-vstack-expressions.md) |
| step06 | 局部变量与赋值 | [step06](docs/step06-locals-assignment.md) |
| step07 | 比较、条件码值与控制流 | [step07](docs/step07-control-flow.md) |
| step08 | 函数与调用约定 | [step08](docs/step08-functions-calls.md) |
| step09 | 指针、数组与 sizeof | [step09](docs/step09-pointers-arrays.md) |
| step10 | 整数类型与类型转换 | [step10](docs/step10-integer-types-casts.md) |
| step11 | 全局变量、字符串、初始化器 | [step11](docs/step11-globals-data-strings.md) |
| step12 | 结构体与联合体 | [step12](docs/step12-struct-union.md) |
| step13 | typedef、enum、switch、goto | [step13](docs/step13-typedef-enum-switch.md) |
| step14 | 宿主符号、PLT 与可变参数 | [step14](docs/step14-host-symbols-varargs.md) |
| step15 | 预处理器 | [step15](docs/step15-preprocessor.md) |
| step16 | 命令行驱动、示例与总结 | [step16](docs/step16-driver-examples.md) |

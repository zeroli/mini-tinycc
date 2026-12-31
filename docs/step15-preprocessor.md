# step15：预处理器（宏、条件编译与 #include）

## 目标

到 step14 为止，源程序必须是"纯 C"，不能写 `#include <stdio.h>` 或 `#define`。
本步在词法分析器和语法分析器之间加入**预处理器**，使流水线变为：

```
源文件 ──▶ Lexer ──▶ Preprocessor ──▶ Parser ──▶ 代码生成 ──▶ 链接/运行
              (TokenSource 接口)
```

tcc 的做法相同：`tccpp.c` 中的 `next()` 函数一边取记号一边展开宏，
语法分析器（`tccgen.c`）完全感知不到预处理的存在。我们的 `Preprocessor`
同样实现了 `TokenSource` 接口，所以 `Parser` 一行代码都不用改。

## 主要文件

| 文件 | 内容 |
|------|------|
| `src/preprocessor.h/.cpp` | 预处理器：指令处理、条件编译、宏展开 |
| `src/token.h` | `Token` 新增 `hideset` 字段（宏展开的"隐藏集"） |
| `src/lexer.cpp` | 允许 UTF-8 字节出现在标识符中（与 GCC 10+ 一致） |
| `src/compiler.h/.cpp` | 新增 `addIncludePath / define / undef / preprocessString / preprocessFile` |
| `include/*.h` | 随编译器发布的最小系统头文件 |
| `tests/test_preprocessor.cpp` | 单元测试 |

## 1. 读取记号：文件栈

```
Preprocessor
 ├── frames_ : vector<Frame>      // #include 嵌套形成的栈
 │     Frame { Lexer, 已退回的记号, 条件编译栈 conds }
 └── pending_ : deque<Token>      // 宏展开产生、尚待输出的记号
```

- `readToken()`：优先从 `pending_` 取；否则从栈顶文件的 Lexer 取；
  文件读到 Eof 时检查 `#if` 是否配对，然后弹栈，回到包含它的文件。
- `unread(tok)`：把记号退回，用于"看一眼下一个记号是不是 `(`"这类场景。
- `readLine()`：读到行尾（下一个 `bol=true` 的记号）为止，用于读取指令内容。

一个 `#` 只有在**行首**（`bol=true`）且不是来自宏展开时才被当作指令。

## 2. 指令

| 指令 | 说明 |
|------|------|
| `#define` / `#undef` | 对象宏、函数宏（含 `...` 变参） |
| `#include "f"` / `<f>` | 引号形式先在当前文件目录查找，再查 `-I` 路径与内置 `include/` 目录；文件名也可以由宏展开得到 |
| `#pragma once` | 记录文件路径（查找头文件得到的路径），再次包含同一路径时直接跳过 |
| `#if / #ifdef / #ifndef / #elif / #else / #endif` | 条件编译 |
| `#error` | 报告编译错误 |
| 其它 `#pragma` | 忽略 |

### 条件编译与 skipGroup

条件为假时调用 `skipGroup()`：持续读取记号，只关注行首的 `#`，
并维护嵌套深度，直到遇到同层的 `#elif/#else/#endif`。被跳过区域中的记号
仍要经过词法分析（这与 tcc 相同），因此里面不能出现无法切分的内容。

每个文件有自己的条件栈 `conds`，元素记录"是否已经有分支被选中"以及
"是否已经出现过 `#else`"，用于检查 `#elif` 出现在 `#else` 之后等错误。

### #if 表达式求值

`evalCondition()` 的步骤与 C 标准一致：

1. 先把 `defined X` / `defined(X)` 替换为 `1` 或 `0`（必须在宏展开**之前**做）；
2. 对剩余记号做宏展开；
3. 仍然剩下的标识符一律视为 `0`；
4. 用一个小型递归下降求值器计算，支持 `?:`、`|| &&`、位运算、比较、移位、
   `+ - * / %`、一元 `! ~ - +` 和括号。除零会报错。

## 3. 宏展开：隐藏集（hide set）

宏展开最难的地方在于**防止无限递归**又不能漏掉合法的再展开，例如：

```c
#define foo foo + 1     // foo 展开后其中的 foo 不能再展开
#define f(x) g(x)
#define g(x) x * 2      // f(1) → g(1) → 1 * 2
```

本项目采用 Dave Prosser 算法：每个记号携带一个"隐藏集"，记录它是由哪些宏展开得到的。
一个标识符的隐藏集中如果已有它自己的名字，就不再展开。

- 对象宏 `M`：替换列表中每个记号的隐藏集 = 原记号隐藏集 ∪ {M}。
- 函数宏 `F(args)`：隐藏集 = 宏名记号的隐藏集 ∪ {F}。
  （标准的 Prosser 算法用的是"宏名与 `)` 隐藏集的交集"，
  本项目做了简化，在常见代码中结果相同。）
- 展开结果放回 `pending_` 的**前端**，继续参与扫描，从而实现再展开。

`hideset` 用 `shared_ptr<const set<string>>` 保存，多数记号共享同一份集合，开销很小。

tcc 的 `tccpp.c` 用的是另一种办法：展开期间把宏标记为"正在展开"（`macro_stack`），
效果类似。隐藏集的写法更接近标准，也更容易验证。

### 参数替换（substitute）

替换列表中的参数分三种情况处理：

| 情况 | 处理 |
|------|------|
| `# param` | 字符串化：用**未展开**的实参拼接成字符串字面量，对 `"` 和 `\` 加转义，记号之间若原本有空白则补一个空格 |
| `a ## b` | 记号粘贴：取两侧记号的拼写拼接后重新词法分析，结果必须恰好是一个记号，否则报错；与 `##` 相邻的参数**不**预展开 |
| 普通参数 | 先对实参完全展开（`expandList`），再代入 |

`__VA_ARGS__` 代表 `...` 对应的所有实参（含逗号）。

### 内置宏与预定义宏

- `__LINE__`、`__FILE__`：根据当前记号的位置动态生成。
- 预定义：`__MINITCC__`、`__STDC__`、`__x86_64__`，以及平台宏
  `_WIN32` / `_WIN64`（Windows）或 `__linux__`（Linux）。

## 4. 内置头文件与命令行选项

`include/` 目录提供最小的 `stddef.h / stdio.h / stdlib.h / string.h / ctype.h`，
里面只有函数声明和少量宏（如 `NULL`、`offsetof`、`EXIT_SUCCESS`）。
函数本身在运行时由 step14 的宿主符号解析从 msvcrt / libc 中找到。

CMake 把该目录的绝对路径通过 `MINITCC_INCLUDE_DIR` 编译进程序，
`Compiler::setupPreprocessor()` 将它追加到搜索路径末尾。

`Compiler` 新增的接口对应 tcc 的命令行选项：

| 接口 | 对应选项 |
|------|----------|
| `addIncludePath(dir)` | `-I dir` |
| `define("N=V")` / `define("F(x)=V")` | `-D` |
| `undef("N")` | `-U` |
| `preprocessString / preprocessFile` | `-E`，输出预处理结果 |

`preprocessToString` 输出时，遇到行首记号就换行，否则若原记号前有空白就补一个空格，
因此结果仍是可读的 C 代码。

## 5. 词法分析的小改动

为了让 `#error 自定义的错误` 和 `#if 0` 中的中文能被正常切分，
Lexer 把字节 `>= 0x80` 视为标识符字符（GCC 10 起也支持 UTF-8 标识符）。

## 测试

`tests/test_preprocessor.cpp` 覆盖：

- 对象宏、函数宏、嵌套展开与自引用宏（`#define x (x + 1)`、`a`↔`b` 互相引用）；
- `#` 字符串化、`##` 粘贴、`__VA_ARGS__`；
- `#if / #elif / #else`、`defined`、嵌套条件；
- `__LINE__ / __FILE__`；
- 使用内置头文件 `<string.h> <stddef.h>` 并调用宿主 `strlen`；
- 写到临时目录的用户头文件（包括 `#pragma once` 与重复包含）；
- `-D` 风格的宏定义；
- `preprocessString` 的精确输出；
- 错误：未闭合的 `#if`、多余的 `#else/#endif`、`#error`、参数个数不符、非法 `#`/`##`、
  未知指令、`#if` 除零、非法粘贴、找不到头文件等。

## 局限

- 不支持 `#line`、`_Pragma`、`__DATE__ / __TIME__`、`__COUNTER__`。
- `#pragma once` 按路径字符串判重，经由不同路径写法包含同一文件时无法识别。
- 被跳过的区域仍要做完整词法分析，不配对的单引号会报错。
- 头文件只覆盖了常用函数，没有 `FILE*`、`stdarg.h` 等。

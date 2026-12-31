# Step 01：源码位置与诊断

## 目标

编译器的第一项基础设施是“出错时告诉用户错在哪里”。本步实现：

* `SourceLoc`：文件名 + 行号 + 列号；
* `CompileError`：带位置的编译错误异常；
* `SourceFile`：把整个源文件读进内存。

## tcc 是怎么做的

tcc 在 `libtcc.c` 中实现 `tcc_error()`：先格式化出 `file:line: error: ...`，
然后 `longjmp(s1->error_jmp_buf, 1)` 跳回 `tcc_compile()` 的入口，
整个编译过程就此终止。行号来自当前正在读的文件 `file->line_num`。

## 我们的做法

* 用 C++ 异常代替 `longjmp`：`errorAt(loc, msg)` 抛出 `CompileError`，
  析构函数会自动清理资源，比 `longjmp` 更安全。
* 每个 token 都携带自己的 `SourceLoc`，因此语法分析器可以精确地报告
  “哪个 token 出错”。文件名用 `shared_ptr<const string>` 共享，
  复制一个 `SourceLoc` 只是复制一个智能指针和两个整数。
* `CompileError::what()` 的格式为 `a.c:3:7: 错误: 缺少分号`，
  与 gcc/tcc 的风格保持一致；`message()` 返回不带位置的原始信息，方便测试。

## 文件

| 文件 | 说明 |
|---|---|
| `src/diag.h/.cpp` | `SourceLoc`、`CompileError`、`errorAt`、`fatalError` |
| `src/source.h/.cpp` | `SourceFile`、`makeSourceFromString`、`loadSourceFile` |
| `tests/test_diag.cpp` | 错误格式、按行取文本、文件不存在 |

## 思考题

为什么 tcc 可以只用一个全局的 `jmp_buf` 而不担心内存泄漏？
（提示：tcc 的大部分内存在 `tcc_delete()` 时统一释放。）

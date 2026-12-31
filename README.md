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

## 学习路线

每一步都是一个独立的 git 提交，并打上 `stepNN` 标签，对应 `docs/` 下的一篇中文文档：

```powershell
git tag                 # 查看所有步骤
git checkout step05     # 切换到第 5 步，查看当时的代码
```

总体设计请先阅读 [docs/step00-architecture.md](docs/step00-architecture.md)。

# Step 03：类型系统与符号表

## 目标

为语义分析准备两个核心数据结构：

* **类型 `Type`**：基本整数类型、指针、数组、函数、结构体/联合体；
* **符号表 `SymbolTable`**：带作用域的名字查找。

## tcc 是怎么做的

tcc 的类型是 `CType { int t; Sym *ref; }`：

* `t` 的低 4 位是基本类型 `VT_VOID/VT_BYTE/VT_SHORT/VT_INT/VT_LLONG/VT_PTR/VT_FUNC/VT_STRUCT`，
  高位是 `VT_UNSIGNED`、`VT_ARRAY`、`VT_CONSTANT` 等标志；
* 指针的被指类型、函数的参数列表、结构体的成员表，都放在 `ref` 指向的 `Sym` 里；
* 结构体布局在 `struct_layout()` 中计算。

符号表方面，tcc 把所有符号（变量、函数、typedef、结构体成员、标签……）都表示为 `Sym`，
通过 `sym_push()` 压栈、`sym_pop()` 弹栈实现作用域；
标签（struct tag）用 `SYM_STRUCT` 位与普通标识符区分。

## 我们的做法

* `Type` 是一棵用 `shared_ptr` 连接的小树，`base` 字段指向被指类型 / 元素类型 / 返回类型。
* 基本类型是全局单例（`tyInt()` 等），派生类型按需新建。
* **结构体布局** `layoutStruct()`：每个成员按自身对齐要求对齐，整个结构体按最大对齐向上取整；
  联合体所有成员偏移为 0，大小取最大成员。
* **寻常算术转换** `usualArithConv()`：先整数提升（char/short → int），
  宽度不同取较宽者，宽度相同且有一方无符号则取无符号。
* `long` 统一为 64 位（LP64 模型），即使在 Win64 上也是如此，文档与代码注释中做了说明。
* `SymbolTable` 是“作用域栈”，每层两张表：普通标识符、标签（tag）。
  这对应 C 语言中两个独立的名字空间，例如 `struct x x;` 是合法的。

## 文件

| 文件 | 说明 |
|---|---|
| `src/types.h/.cpp` | `Type`、类型构造函数、结构体布局、算术转换、`typeToString` |
| `src/symtab.h/.cpp` | `Symbol`、`SymbolTable` |
| `tests/test_types.cpp` | 大小、布局、转换规则、作用域遮蔽、标签名字空间 |

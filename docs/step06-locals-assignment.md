# Step 06：局部变量、赋值与自增自减

## 目标

```c
int main() {
    int a = 5, b;
    b = a++ * 2;
    a += b;
    return a;
}
```

## 局部变量的存储

局部变量位于栈帧中，地址是 `rbp + 负偏移`。`CodeGen::allocLocal(size, align)`
把 `loc` 向下移动并对齐 —— 与 tcc 中 `loc = (loc - size) & -align` 完全相同。
函数结束时 `loc` 的最终值决定了序言中 `sub rsp, N` 的 N（上一步讲的回填）。

变量名通过 `SymbolTable` 映射到偏移。每个 `{ }` 都是一个新作用域
（`pushScope`/`popScope`），内层可以遮蔽外层同名变量。
为简单起见，离开作用域后变量的栈空间并不回收。

使用变量时，`pushIdent` 压入 `SValue{kind=Local, lval=true, c=偏移}`。
注意此时**没有生成任何代码**，直到运算需要时才由 `gv()` 生成 `mov`。

## 赋值：vstore

```
a = b + 1

压入 a (Local lval)        [a]
压入 b, 1, genOp(+)        [a, Reg r]
vstore                      mov [rbp-4], r ; 弹出 a      [Reg r]
```

`vstore()`（tcc 同名函数）：

1. 把右值转换为左值的类型（`genCast`）；
2. `gv()` 把右值装入寄存器；
3. 根据左值的位置（Local / Reg / LLocal）调用后端 `store()` 生成存储指令；
4. 删除左值项，栈顶留下“赋值表达式的值”（所以 `a = b = c` 能工作）。

## 复合赋值：vdup 的妙用

`a += b` 被编译为：

```
[a]  --vdup-->  [a, a]  --压入 b-->  [a, a, b]  --genOp(+)-->  [a, a+b]  --vstore-->  [a+b]
```

`vdup` 复制的是“描述”而不是值，所以如果 `a` 是 `[reg+c]` 这样的左值，两份副本
共享同一个地址寄存器。这就是上一步强调 `gv()` 必须返回**独占寄存器**的原因：
否则计算 `a+b` 时原地修改寄存器，会破坏另一份副本中的地址。

## 自增自减

* `++x` 就是 `x += 1`，结果为新值；
* `x++` 需要旧值：

```
[x] → vdup → [x, x] → gv → [x, 旧] → vswap → [旧, x]
    → vdup → [旧, x, x] → 压入 1 → genOp(+) → [旧, x, 新]
    → vstore → [旧, 新] → vpop → [旧]
```

这段“值栈体操”几乎逐行对应 tcc 中的 `inc()` 函数。

## 文件

| 文件 | 变更 |
|---|---|
| `src/codegen.*`、`src/x86_64_gen.cpp` | `vstore()`、后端 `store()` |
| `src/parser.*` | 局部声明、作用域、标识符、赋值与复合赋值、前后缀 `++/--` |
| `tests/test_locals.cpp` | 声明、各种复合赋值、自增自减、遮蔽、除法与寄存器冲突、错误 |

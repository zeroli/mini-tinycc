# Step 04：x86-64 指令编码器、段与可执行内存

## 目标

在写任何“编译”逻辑之前，先搞定最底层的三件事：

1. **Section**：存放机器码/数据的字节缓冲区；
2. **X86Asm**：把“指令”编码成字节；
3. **ExecMemory**：申请可执行内存，把字节放进去并执行。

本步结束时，我们可以手写几条指令并在进程内运行它们 —— 这正是 `tcc -run` 的本质。

## tcc 是怎么做的

* tcc 没有汇编器中间层，`x86_64-gen.c` 中直接 `o(0xc3)`（写入 `ret`）、
  `oad(0xe9, t)`（写入 `jmp rel32` 并返回位移字段地址）。全局变量 `ind` 是当前写入位置。
* 内存操作数由 `gen_modrm64()` 生成：根据偏移大小选择 `disp8` 或 `disp32`。
* `tccrun.c` 的 `tcc_relocate()` 把各个段复制到 `mmap`/`VirtualAlloc` 得到的内存，
  再用 `set_pages_executable()` 设置页面权限。

## 我们的做法

### 编码要点

```
[前缀] [REX] 操作码 [ModRM] [SIB] [位移] [立即数]
REX   = 0100 W R X B
ModRM = mod(2) reg(3) rm(3)
```

* **REX.W** 选择 64 位操作数；R/B 位把寄存器编号扩展到 r8~r15。
* **mod**：`11` 寄存器；`00` 无位移；`01` 8 位位移；`10` 32 位位移。
  `modrmMem()` 自动选择最短形式。
* 两个经典“坑”：
  * `rsp/r12` 作为基址时必须加 SIB 字节 `0x24`；
  * `rbp/r13` 不能用 `mod=00`（那表示 RIP 相对寻址 / 无基址），所以至少要带 `disp8=0`。
* 字节寄存器：没有 REX 前缀时编号 4~7 表示 `ah/ch/dh/bh`，
  有 REX 前缀（哪怕是空的 `0x40`）时才表示 `spl/bpl/sil/dil`。
* `movImm` 根据立即数大小选择 `mov r32, imm32`（自动清高位）、
  `mov r64, simm32` 或 `movabs r64, imm64`。
* 所有跳转/调用都用 **rel32** 形式，函数返回 rel32 字段的位置，供以后回填；
  `patchRel32(pos, target)` 写入 `target - (pos + 4)`。

### 调用约定常量

`kArgRegs` 根据宿主平台给出参数寄存器：

| 平台 | 参数寄存器 | 备注 |
|---|---|---|
| Win64 | rcx, rdx, r8, r9 | 调用者需预留 32 字节影子空间 |
| System V | rdi, rsi, rdx, rcx, r8, r9 | 可变参数函数需设置 al |

### 可执行内存

`ExecMemory` 在 Windows 上用 `VirtualAlloc(PAGE_EXECUTE_READWRITE)`，其他平台用 `mmap`。
为简单起见代码和数据共用一块 RWX 内存（tcc 会分别设置权限）。

## 文件

| 文件 | 说明 |
|---|---|
| `src/section.h` | `Section` 字节缓冲区 |
| `src/x86_64_asm.h/.cpp` | 寄存器、条件码、`X86Asm` 编码器、ABI 常量 |
| `src/jit_memory.h/.cpp` | `ExecMemory` |
| `tests/test_x86_64_asm.cpp` | 逐字节核对编码；在 JIT 内存中运行手写代码 |

// x86_64_asm.h —— x86-64 指令编码器
//
// tcc 的 x86_64-gen.c 里用 o(0x...)、oad(op, imm)、gen_modrm64() 等小函数
// 直接把指令字节写进 text 段。这里把这些“拼字节”的工作集中到 X86Asm 类中，
// 每个成员函数对应一条（或一类）机器指令，上层不需要关心编码细节。
//
// x86-64 指令格式速记：
//   [前缀] [REX] 操作码 [ModRM] [SIB] [位移] [立即数]
//   REX  = 0100WRXB：W=1 表示 64 位操作数；R/X/B 分别扩展 ModRM.reg、SIB.index、ModRM.rm
//   ModRM = mod(2) reg(3) rm(3)：mod=11 表示寄存器操作数，否则是内存操作数
#pragma once

#include <cstdint>

#include "section.h"

namespace mtcc {

enum Reg : int {
    RAX = 0, RCX, RDX, RBX, RSP, RBP, RSI, RDI,
    R8, R9, R10, R11, R12, R13, R14, R15,
    // 伪寄存器：作为内存操作数的“基址”时表示 RIP 相对寻址 [rip + disp32]。
    // 访问全局变量时用它：disp32 由链接器通过 PC32 重定位填写（见 ripDispPos）。
    RIP = 16,
};

const char* regName(int r);

// 条件码（Jcc/SETcc 指令的低 4 位）。cc ^ 1 即为相反条件。
enum Cond : int {
    CC_B = 0x2,  // 无符号 <
    CC_AE = 0x3, // 无符号 >=
    CC_E = 0x4,  // ==
    CC_NE = 0x5, // !=
    CC_BE = 0x6, // 无符号 <=
    CC_A = 0x7,  // 无符号 >
    CC_L = 0xC,  // 有符号 <
    CC_GE = 0xD, // 有符号 >=
    CC_LE = 0xE, // 有符号 <=
    CC_G = 0xF,  // 有符号 >
};

// 双操作数算术指令（编码中的 /digit 扩展码）
enum AluOp : int { ALU_ADD = 0, ALU_OR = 1, ALU_AND = 4, ALU_SUB = 5, ALU_XOR = 6, ALU_CMP = 7 };

// 移位指令的 /digit 扩展码
enum ShiftOp : int { SH_SHL = 4, SH_SHR = 5, SH_SAR = 7 };

// 宿主平台的调用约定
#ifdef _WIN32
constexpr bool kWin64 = true;
constexpr int kArgRegs[] = {RCX, RDX, R8, R9};
#else
constexpr bool kWin64 = false;
constexpr int kArgRegs[] = {RDI, RSI, RDX, RCX, R8, R9};
#endif
constexpr int kNumArgRegs = static_cast<int>(sizeof(kArgRegs) / sizeof(kArgRegs[0]));

class X86Asm {
public:
    explicit X86Asm(Section& text) : s_(text) {}

    size_t pos() const { return s_.size(); }
    // 最近一条以 RIP 为基址的指令中 disp32 字段的位置
    size_t ripDispPos() const { return ripDispPos_; }
    Section& section() { return s_; }

    // ---- 数据传送 ----
    void movImm(int r, int64_t v);  // r = v
    void movRR(int dst, int src);   // dst = src（64 位）
    // dst = *(size 字节*)(base + disp)，并按 isUnsigned 零扩展/符号扩展到 64 位
    void load(int dst, int base, int32_t disp, int size, bool isUnsigned);
    // *(size 字节*)(base + disp) = src 的低 size 字节
    void store(int src, int base, int32_t disp, int size);
    void lea(int dst, int base, int32_t disp);
    // lea dst, [rip + disp32]；返回 disp32 字段的位置，由链接器回填
    size_t leaRip(int dst);
    // 寄存器原地扩展：把低 size 字节零扩展/符号扩展为 64 位
    void extend(int r, int size, bool isUnsigned);

    // ---- 运算 ----
    void alu(AluOp op, int dst, int src);        // dst op= src
    void aluImm(AluOp op, int dst, int32_t imm); // dst op= imm
    void imul(int dst, int src);
    void cqo();                                  // rdx:rax = 符号扩展(rax)
    void idiv(int r);                            // 有符号 rdx:rax / r
    void div(int r);                             // 无符号
    void neg(int r);
    void notr(int r);
    void shiftCl(ShiftOp op, int r);             // r = r 移位 cl
    void test(int a, int b);
    void setcc(int cc, int r);                   // r = 条件成立 ? 1 : 0

    // ---- 控制流 ----
    // 发射带 32 位相对位移的跳转/调用，返回位移字段的位置（稍后回填）
    size_t jmp32();
    size_t jcc32(int cc);
    size_t call32();
    void callReg(int r);
    void ret();
    void push(int r);
    void pop(int r);
    void leave();
    // sub rsp, imm32（固定 32 位立即数形式），返回立即数位置，用于函数结束后回填栈帧大小
    size_t subRsp32();

    // 把位于 relPos 的 rel32 字段回填为跳到 target
    void patchRel32(size_t relPos, size_t target);

private:
    void rex(bool w, int reg, int rm, bool force = false);
    void modrmReg(int reg, int rm);
    void modrmMem(int reg, int base, int32_t disp);
    void emit8(uint8_t b) { s_.emit8(b); }
    void emit32(uint32_t v) { s_.emit32(v); }

    Section& s_;
    size_t ripDispPos_ = 0;
};

} // namespace mtcc

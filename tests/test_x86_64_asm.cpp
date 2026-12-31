#include <vector>

#include "jit_memory.h"
#include "test_framework.h"
#include "x86_64_asm.h"

using namespace mtcc;

using Bytes = std::vector<uint8_t>;

// 用 X86Asm 生成一条指令，返回它的机器码
template <typename F>
static Bytes enc(F f) {
    Section s(".text");
    X86Asm a(s);
    f(a);
    return s.bytes();
}

// 期望的字节序列均可用 objdump / 在线汇编器核对
TEST(X86Asm, MovEncodings) {
    EXPECT_TRUE(enc([](X86Asm& a) { a.movRR(RAX, RCX); }) == (Bytes{0x48, 0x89, 0xC8}));
    EXPECT_TRUE(enc([](X86Asm& a) { a.movRR(R9, RAX); }) == (Bytes{0x49, 0x89, 0xC1}));
    EXPECT_TRUE(enc([](X86Asm& a) { a.movImm(RAX, 42); }) == (Bytes{0xB8, 42, 0, 0, 0}));
    EXPECT_TRUE(enc([](X86Asm& a) { a.movImm(R8, -1); }) ==
                (Bytes{0x49, 0xC7, 0xC0, 0xFF, 0xFF, 0xFF, 0xFF}));
    EXPECT_EQ(enc([](X86Asm& a) { a.movImm(RCX, 0x123456789LL); }).size(), 10u); // movabs
}

TEST(X86Asm, MemoryOperands) {
    // movsxd rax, dword [rbp-8]
    EXPECT_TRUE(enc([](X86Asm& a) { a.load(RAX, RBP, -8, 4, false); }) == (Bytes{0x48, 0x63, 0x45, 0xF8}));
    // mov r9, [rsp]   —— rsp 作基址需要 SIB 字节 0x24
    EXPECT_TRUE(enc([](X86Asm& a) { a.load(R9, RSP, 0, 8, false); }) == (Bytes{0x4C, 0x8B, 0x0C, 0x24}));
    // movzx eax, byte [rcx]
    EXPECT_TRUE(enc([](X86Asm& a) { a.load(RAX, RCX, 0, 1, true); }) == (Bytes{0x0F, 0xB6, 0x01}));
    // mov [rbp-16], cl
    EXPECT_TRUE(enc([](X86Asm& a) { a.store(RCX, RBP, -16, 1); }) == (Bytes{0x88, 0x4D, 0xF0}));
    // mov [rax], sil —— 需要空 REX 前缀 0x40
    EXPECT_TRUE(enc([](X86Asm& a) { a.store(RSI, RAX, 0, 1); }) == (Bytes{0x40, 0x88, 0x30}));
    // mov word [rax+0x200], dx
    EXPECT_TRUE(enc([](X86Asm& a) { a.store(RDX, RAX, 0x200, 2); }) ==
                (Bytes{0x66, 0x89, 0x90, 0x00, 0x02, 0x00, 0x00}));
    // lea rax, [rbp-24]
    EXPECT_TRUE(enc([](X86Asm& a) { a.lea(RAX, RBP, -24); }) == (Bytes{0x48, 0x8D, 0x45, 0xE8}));
}

TEST(X86Asm, ArithmeticEncodings) {
    EXPECT_TRUE(enc([](X86Asm& a) { a.alu(ALU_ADD, RAX, RCX); }) == (Bytes{0x48, 0x01, 0xC8}));
    EXPECT_TRUE(enc([](X86Asm& a) { a.alu(ALU_CMP, R10, R11); }) == (Bytes{0x4D, 0x39, 0xDA}));
    EXPECT_TRUE(enc([](X86Asm& a) { a.aluImm(ALU_SUB, RSP, 16); }) == (Bytes{0x48, 0x83, 0xEC, 0x10}));
    EXPECT_TRUE(enc([](X86Asm& a) { a.aluImm(ALU_ADD, RAX, 1000); }) ==
                (Bytes{0x48, 0x81, 0xC0, 0xE8, 0x03, 0x00, 0x00}));
    EXPECT_TRUE(enc([](X86Asm& a) { a.imul(RAX, RCX); }) == (Bytes{0x48, 0x0F, 0xAF, 0xC1}));
    EXPECT_TRUE(enc([](X86Asm& a) { a.idiv(RCX); }) == (Bytes{0x48, 0xF7, 0xF9}));
    EXPECT_TRUE(enc([](X86Asm& a) { a.shiftCl(SH_SAR, RAX); }) == (Bytes{0x48, 0xD3, 0xF8}));
    // setl al; movzx eax, al
    EXPECT_TRUE(enc([](X86Asm& a) { a.setcc(CC_L, RAX); }) == (Bytes{0x0F, 0x9C, 0xC0, 0x0F, 0xB6, 0xC0}));
    // movsxd rcx, ecx
    EXPECT_TRUE(enc([](X86Asm& a) { a.extend(RCX, 4, false); }) == (Bytes{0x48, 0x63, 0xC9}));
}

TEST(X86Asm, StackAndJumps) {
    EXPECT_TRUE(enc([](X86Asm& a) { a.push(RBP); }) == (Bytes{0x55}));
    EXPECT_TRUE(enc([](X86Asm& a) { a.push(R12); }) == (Bytes{0x41, 0x54}));
    EXPECT_TRUE(enc([](X86Asm& a) { a.pop(R9); }) == (Bytes{0x41, 0x59}));
    // 向前跳转：先发射，后回填
    Bytes b = enc([](X86Asm& a) {
        size_t rel = a.jmp32();
        a.ret();
        a.patchRel32(rel, a.pos());
    });
    EXPECT_TRUE(b == (Bytes{0xE9, 0x01, 0x00, 0x00, 0x00, 0xC3}));
}

// 把一段机器码放进可执行内存并调用 —— 这就是 tcc -run 的本质
TEST(Jit, RunHandWrittenCode) {
    Section s(".text");
    X86Asm a(s);
    a.movImm(RAX, 42);
    a.ret();
    ExecMemory mem(s.size());
    std::memcpy(mem.ptr(), s.data(), s.size());
    mem.finalize();
    auto fn = reinterpret_cast<int (*)()>(mem.ptr());
    EXPECT_EQ(fn(), 42);
}

TEST(Jit, ArgumentsFollowHostAbi) {
    // long f(long a, long b) { return a * b + a; }
    Section s(".text");
    X86Asm a(s);
    a.movRR(RAX, kArgRegs[0]);
    a.imul(RAX, kArgRegs[1]);
    a.alu(ALU_ADD, RAX, kArgRegs[0]);
    a.ret();
    ExecMemory mem(s.size());
    std::memcpy(mem.ptr(), s.data(), s.size());
    mem.finalize();
    auto fn = reinterpret_cast<long long (*)(long long, long long)>(mem.ptr());
    EXPECT_EQ(fn(6, 7), 48LL);
}

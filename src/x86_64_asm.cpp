#include "x86_64_asm.h"

namespace mtcc {

const char* regName(int r) {
    static const char* names[] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi",
                                  "r8",  "r9",  "r10", "r11", "r12", "r13", "r14", "r15"};
    return r >= 0 && r < 16 ? names[r] : "?";
}

static bool fitsInt8(int64_t v) { return v >= -128 && v <= 127; }

// 发射 REX 前缀。reg 对应 ModRM.reg，rm 对应 ModRM.rm（或操作码中的寄存器）。
// force=true 用于访问 spl/bpl/sil/dil 这些“需要 REX 才能编码”的字节寄存器。
void X86Asm::rex(bool w, int reg, int rm, bool force) {
    uint8_t b = 0x40 | (w ? 8 : 0) | ((reg & 8) ? 4 : 0) | ((rm & 8) ? 1 : 0);
    if (b != 0x40 || force) emit8(b);
}

void X86Asm::modrmReg(int reg, int rm) { emit8(static_cast<uint8_t>(0xC0 | ((reg & 7) << 3) | (rm & 7))); }

// 内存操作数 [base + disp]，自动选择最短的编码
void X86Asm::modrmMem(int reg, int base, int32_t disp) {
    if (base == RIP) {
        // mod=00 rm=101：[rip + disp32]，地址相对于“下一条指令”的起点
        emit8(static_cast<uint8_t>(((reg & 7) << 3) | 5));
        ripDispPos_ = pos();
        emit32(static_cast<uint32_t>(disp));
        return;
    }
    int mod;
    if (disp == 0 && (base & 7) != RBP) mod = 0; // [rbp]/[r13] 在 mod=00 时有特殊含义，不能用
    else if (fitsInt8(disp)) mod = 1;
    else mod = 2;
    emit8(static_cast<uint8_t>((mod << 6) | ((reg & 7) << 3) | (base & 7)));
    if ((base & 7) == RSP) emit8(0x24); // rsp/r12 作基址时必须带 SIB 字节
    if (mod == 1) emit8(static_cast<uint8_t>(disp));
    else if (mod == 2) emit32(static_cast<uint32_t>(disp));
}

void X86Asm::movImm(int r, int64_t v) {
    if (v >= 0 && v <= 0xFFFFFFFFLL) {
        // mov r32, imm32：写 32 位寄存器会自动把高 32 位清零，编码最短
        rex(false, 0, r);
        emit8(static_cast<uint8_t>(0xB8 + (r & 7)));
        emit32(static_cast<uint32_t>(v));
    } else if (v >= INT32_MIN && v <= INT32_MAX) {
        rex(true, 0, r); // mov r64, imm32（符号扩展）
        emit8(0xC7);
        modrmReg(0, r);
        emit32(static_cast<uint32_t>(v));
    } else {
        rex(true, 0, r); // movabs r64, imm64
        emit8(static_cast<uint8_t>(0xB8 + (r & 7)));
        s_.emit64(static_cast<uint64_t>(v));
    }
}

void X86Asm::movRR(int dst, int src) {
    rex(true, src, dst);
    emit8(0x89);
    modrmReg(src, dst);
}

void X86Asm::load(int dst, int base, int32_t disp, int size, bool isUnsigned) {
    switch (size) {
    case 1:
        rex(!isUnsigned, dst, base);
        emit8(0x0F);
        emit8(isUnsigned ? 0xB6 : 0xBE); // movzx r32, m8 / movsx r64, m8
        break;
    case 2:
        rex(!isUnsigned, dst, base);
        emit8(0x0F);
        emit8(isUnsigned ? 0xB7 : 0xBF); // movzx r32, m16 / movsx r64, m16
        break;
    case 4:
        rex(!isUnsigned, dst, base);
        emit8(isUnsigned ? 0x8B : 0x63); // mov r32, m32 / movsxd r64, m32
        break;
    default:
        rex(true, dst, base);
        emit8(0x8B); // mov r64, m64
        break;
    }
    modrmMem(dst, base, disp);
}

void X86Asm::store(int src, int base, int32_t disp, int size) {
    switch (size) {
    case 1:
        rex(false, src, base, src >= RSP && src <= RDI);
        emit8(0x88);
        break;
    case 2:
        emit8(0x66); // 操作数大小前缀：16 位
        rex(false, src, base);
        emit8(0x89);
        break;
    case 4:
        rex(false, src, base);
        emit8(0x89);
        break;
    default:
        rex(true, src, base);
        emit8(0x89);
        break;
    }
    modrmMem(src, base, disp);
}

void X86Asm::lea(int dst, int base, int32_t disp) {
    rex(true, dst, base);
    emit8(0x8D);
    modrmMem(dst, base, disp);
}

size_t X86Asm::leaRip(int dst) {
    rex(true, dst, 0);
    emit8(0x8D);
    emit8(static_cast<uint8_t>(((dst & 7) << 3) | 5)); // mod=00 rm=101：RIP 相对寻址
    size_t p = pos();
    emit32(0);
    return p;
}

void X86Asm::extend(int r, int size, bool isUnsigned) {
    switch (size) {
    case 1:
        rex(!isUnsigned, r, r, r >= RSP && r <= RDI);
        emit8(0x0F);
        emit8(isUnsigned ? 0xB6 : 0xBE);
        break;
    case 2:
        rex(!isUnsigned, r, r);
        emit8(0x0F);
        emit8(isUnsigned ? 0xB7 : 0xBF);
        break;
    case 4:
        if (isUnsigned) {
            rex(false, r, r); // mov r32, r32：高 32 位清零
            emit8(0x89);
        } else {
            rex(true, r, r); // movsxd r64, r32
            emit8(0x63);
        }
        break;
    default: return; // 64 位无需扩展
    }
    modrmReg(r, r);
}

void X86Asm::alu(AluOp op, int dst, int src) {
    rex(true, src, dst);
    emit8(static_cast<uint8_t>(op * 8 + 1)); // 例如 add r/m64, r64 = 0x01
    modrmReg(src, dst);
}

void X86Asm::aluImm(AluOp op, int dst, int32_t imm) {
    rex(true, 0, dst);
    if (fitsInt8(imm)) {
        emit8(0x83);
        modrmReg(op, dst);
        emit8(static_cast<uint8_t>(imm));
    } else {
        emit8(0x81);
        modrmReg(op, dst);
        emit32(static_cast<uint32_t>(imm));
    }
}

void X86Asm::imul(int dst, int src) {
    rex(true, dst, src);
    emit8(0x0F);
    emit8(0xAF);
    modrmReg(dst, src);
}

void X86Asm::cqo() {
    emit8(0x48);
    emit8(0x99);
}

void X86Asm::idiv(int r) {
    rex(true, 0, r);
    emit8(0xF7);
    modrmReg(7, r);
}

void X86Asm::div(int r) {
    rex(true, 0, r);
    emit8(0xF7);
    modrmReg(6, r);
}

void X86Asm::neg(int r) {
    rex(true, 0, r);
    emit8(0xF7);
    modrmReg(3, r);
}

void X86Asm::notr(int r) {
    rex(true, 0, r);
    emit8(0xF7);
    modrmReg(2, r);
}

void X86Asm::shiftCl(ShiftOp op, int r) {
    rex(true, 0, r);
    emit8(0xD3);
    modrmReg(op, r);
}

void X86Asm::test(int a, int b) {
    rex(true, b, a);
    emit8(0x85);
    modrmReg(b, a);
}

void X86Asm::setcc(int cc, int r) {
    rex(false, 0, r, r >= RSP && r <= RDI);
    emit8(0x0F);
    emit8(static_cast<uint8_t>(0x90 + cc));
    modrmReg(0, r);
    extend(r, 1, true); // movzx r32, r8
}

size_t X86Asm::jmp32() {
    emit8(0xE9);
    size_t p = pos();
    emit32(0);
    return p;
}

size_t X86Asm::jcc32(int cc) {
    emit8(0x0F);
    emit8(static_cast<uint8_t>(0x80 + cc));
    size_t p = pos();
    emit32(0);
    return p;
}

size_t X86Asm::call32() {
    emit8(0xE8);
    size_t p = pos();
    emit32(0);
    return p;
}

void X86Asm::callReg(int r) {
    rex(false, 0, r);
    emit8(0xFF);
    modrmReg(2, r);
}

void X86Asm::ret() { emit8(0xC3); }

void X86Asm::push(int r) {
    rex(false, 0, r);
    emit8(static_cast<uint8_t>(0x50 + (r & 7)));
}

void X86Asm::pop(int r) {
    rex(false, 0, r);
    emit8(static_cast<uint8_t>(0x58 + (r & 7)));
}

void X86Asm::leave() { emit8(0xC9); }

size_t X86Asm::subRsp32() {
    emit8(0x48);
    emit8(0x81);
    modrmReg(ALU_SUB, RSP);
    size_t p = pos();
    emit32(0);
    return p;
}

void X86Asm::patchRel32(size_t relPos, size_t target) {
    s_.write32(relPos, static_cast<uint32_t>(static_cast<int64_t>(target) - static_cast<int64_t>(relPos + 4)));
}

} // namespace mtcc

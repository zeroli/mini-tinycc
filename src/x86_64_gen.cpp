// x86_64_gen.cpp —— x86-64 后端（对应 tcc 的 x86_64-gen.c）
//
// 这里的函数知道具体的指令与调用约定；codegen.cpp 中的平台无关代码通过它们生成机器码。
#include "codegen.h"

namespace mtcc {

void CodeGen::needCode() {
    if (!inFunction_) errorAt(loc, "需要常量表达式");
}

// 把 v 描述的值装入寄存器 r（tcc 的 load）
void CodeGen::load(int r, const SValue& v) {
    const TypePtr& t = v.type;
    int size = t->size;
    bool uns = t->isUnsigned;
    switch (v.kind) {
    case VKind::Const:
        if (v.lval) {
            // 全局变量：mov r, [rip + sym]。与 lea 一样，disp32 是指令的最后 4 字节，加数为 c-4
            if (v.sym < 0) errorAt(loc, "内部错误：常量左值");
            asm_.load(r, RIP, 0, size, uns);
            linker_.addReloc(SecKind::Text, asm_.ripDispPos(), v.sym, RelType::PC32, v.c - 4);
        } else if (v.sym >= 0) {
            // 符号地址：lea r, [rip + sym]，位移由链接器通过 PC32 重定位填写。
            // rel32 相对于“下一条指令”，而它就在 rel32 字段之后 4 字节，故加数为 -4。
            size_t p = asm_.leaRip(r);
            linker_.addReloc(SecKind::Text, p, v.sym, RelType::PC32, v.c - 4);
        } else {
            asm_.movImm(r, v.c);
        }
        break;
    case VKind::Local:
        if (v.lval) asm_.load(r, RBP, static_cast<int32_t>(v.c), size, uns);
        else asm_.lea(r, RBP, static_cast<int32_t>(v.c)); // 局部变量的地址
        break;
    case VKind::Reg:
        if (v.lval) asm_.load(r, v.reg, static_cast<int32_t>(v.c), size, uns);
        else if (v.c != 0) asm_.lea(r, v.reg, static_cast<int32_t>(v.c)); // 地址 reg + c
        else if (r != v.reg) asm_.movRR(r, v.reg);
        break;
    case VKind::LLocal:
        // 先从栈槽中取出地址，再从该地址取值
        asm_.load(r, RBP, v.slot, 8, true);
        asm_.load(r, r, static_cast<int32_t>(v.c), size, uns);
        break;
    case VKind::Cmp:
        asm_.setcc(static_cast<int>(v.c), r);
        break;
    case VKind::Jmp:
    case VKind::JmpI: {
        // 顺序执行到这里：值为 fall；从跳转链跳过来：值为 !fall
        int fall = v.kind == VKind::Jmp ? 0 : 1;
        asm_.movImm(r, fall);
        size_t over = asm_.jmp32();
        gsym(static_cast<int>(v.c));
        asm_.movImm(r, fall ^ 1);
        asm_.patchRel32(over, asm_.pos());
        break;
    }
    }
}

// 把寄存器 r 的值存入左值 v（tcc 的 store）
void CodeGen::store(int r, const SValue& v) {
    int size = v.type->size;
    switch (v.kind) {
    case VKind::Local: asm_.store(r, RBP, static_cast<int32_t>(v.c), size); break;
    case VKind::Reg: asm_.store(r, v.reg, static_cast<int32_t>(v.c), size); break;
    case VKind::LLocal: {
        int32_t slot = v.slot, disp = static_cast<int32_t>(v.c);
        int ra = getReg(); // 地址被溢出过：先取回地址
        asm_.load(ra, RBP, slot, 8, true);
        asm_.store(r, ra, disp, size);
        break;
    }
    case VKind::Const:
        if (v.sym < 0) errorAt(loc, "内部错误：不能存入常量");
        asm_.store(r, RIP, 0, size); // 全局变量：mov [rip + sym], r
        linker_.addReloc(SecKind::Text, asm_.ripDispPos(), v.sym, RelType::PC32, v.c - 4);
        break;
    default: errorAt(loc, "内部错误：非法的左值");
    }
}

static int condCode(TK op, bool uns) {
    switch (op) {
    case TK::Eq: return CC_E;
    case TK::Ne: return CC_NE;
    case TK::Lt: return uns ? CC_B : CC_L;
    case TK::Le: return uns ? CC_BE : CC_LE;
    case TK::Gt: return uns ? CC_A : CC_G;
    case TK::Ge: return uns ? CC_AE : CC_GE;
    default: return -1;
    }
}

// 整数二元运算（tcc 的 gen_opi）。调用前两个操作数已转换为同一类型。
void CodeGen::genOpInt(TK op) {
    if (isFlagLike(vstack_.size() - 1)) gv(); // 右操作数若在标志位中，先物化
    size_t ia = vstack_.size() - 2, ib = vstack_.size() - 1;
    TypePtr t = vstack_[ia].type;
    bool uns = t->isUnsigned;
    int resultReg;

    if (op == TK::Slash || op == TK::Percent) {
        // idiv 固定使用 rdx:rax 作为被除数，商在 rax、余数在 rdx
        if (refCount(RDX)) saveReg(RDX);
        loadInto(ib, RCX);
        loadInto(ia, RAX);
        if (uns) {
            asm_.movImm(RDX, 0);
            asm_.div(RCX);
        } else {
            asm_.cqo();
            asm_.idiv(RCX);
        }
        resultReg = op == TK::Slash ? RAX : RDX;
    } else if (op == TK::Shl || op == TK::Shr) {
        // 变量移位的位数必须放在 cl 中
        loadInto(ib, RCX);
        int r = gvAt(ia);
        asm_.shiftCl(op == TK::Shl ? SH_SHL : (uns ? SH_SHR : SH_SAR), r);
        resultReg = r;
    } else {
        // 常量放在右边，便于使用立即数形式（加法、乘法等满足交换律）
        bool commutative = op == TK::Plus || op == TK::Star || op == TK::Amp || op == TK::Or ||
                           op == TK::Xor || op == TK::Eq || op == TK::Ne;
        if (commutative && vstack_[ia].kind == VKind::Const && !vstack_[ia].lval && vstack_[ia].sym < 0) {
            vswap();
        }
        int r = gvAt(ia);
        const SValue& b = vstack_[ib];
        bool imm = b.kind == VKind::Const && !b.lval && b.sym < 0 && b.c >= INT32_MIN && b.c <= INT32_MAX &&
                   op != TK::Star;
        int rb = imm ? -1 : gvAt(ib);
        int32_t ic = static_cast<int32_t>(vstack_[ib].c);
        AluOp alu = ALU_ADD;
        switch (op) {
        case TK::Plus: alu = ALU_ADD; break;
        case TK::Minus: alu = ALU_SUB; break;
        case TK::Amp: alu = ALU_AND; break;
        case TK::Or: alu = ALU_OR; break;
        case TK::Xor: alu = ALU_XOR; break;
        case TK::Star: break;
        default: alu = ALU_CMP; break; // 比较
        }
        if (op == TK::Star) asm_.imul(r, rb);
        else if (imm) asm_.aluImm(alu, r, ic);
        else asm_.alu(alu, r, rb);
        int cc = condCode(op, uns);
        if (cc >= 0) {
            // 比较：结果先留在标志位里（Cmp），等到真正需要 0/1 时才用 setcc 物化。
            // 如果它马上被 if/while 使用，就直接生成 jcc，一条多余指令都没有。
            vpop();
            SValue& res = vtop();
            res.kind = VKind::Cmp;
            res.lval = false;
            res.reg = -1;
            res.c = cc;
            return;
        }
        resultReg = r;
    }

    vpop();
    SValue& res = vtop();
    res.kind = VKind::Reg;
    res.lval = false;
    res.reg = resultReg;
    res.c = 0;
    // 32 位类型的加、减、乘、左移可能溢出到高 32 位，需要重新规范化
    if (t->size == 4 && (op == TK::Plus || op == TK::Minus || op == TK::Star || op == TK::Shl))
        asm_.extend(resultReg, 4, uns);
}

// ---------------------------------------------------------------------------
// 函数序言与尾声
// ---------------------------------------------------------------------------

std::vector<int> CodeGen::genProlog(int nparams) {
    inFunction_ = true;
    loc_ = 0;
    retChain_ = 0;
    asm_.push(RBP);
    asm_.movRR(RBP, RSP);
    // 此时还不知道栈帧多大：先写一个占位的 sub rsp, 0，函数结束时再回填（tcc 也是这么做的）
    frameSizePos_ = asm_.subRsp32();

    // 参数的位置。进入函数并 push rbp 之后，栈的布局为：
    //   [rbp+0]  旧 rbp      [rbp+8]  返回地址      [rbp+16] 起：调用者准备的参数区
    // Win64：调用者总会预留 4 个 8 字节的“影子空间”（shadow space）给前 4 个寄存器参数，
    //        所以参数 i 永远位于 rbp+16+8*i，只需把 rcx/rdx/r8/r9 存回影子空间。
    // System V：前 6 个参数在寄存器中且没有影子空间，需要在栈帧中另分配位置保存；
    //        第 7 个起位于 rbp+16+8*(i-6)。
    std::vector<int> offs(static_cast<size_t>(nparams));
    for (int i = 0; i < nparams; ++i) {
        if (kWin64) {
            offs[i] = 16 + 8 * i;
            if (i < kNumArgRegs) asm_.store(kArgRegs[i], RBP, offs[i], 8);
        } else if (i < kNumArgRegs) {
            offs[i] = allocLocal(8, 8);
            asm_.store(kArgRegs[i], RBP, offs[i], 8);
        } else {
            offs[i] = 16 + 8 * (i - kNumArgRegs);
        }
    }
    return offs;
}

// switch 的分派代码：线性比较（tcc 会先排序，再生成二分查找；case 很多时更快）
//   cmp rax, 值1 ; je case1
//   cmp rax, 值2 ; je case2
//   ...
//   jmp <没有匹配>        ← 返回这个跳转链，由调用者回填到 default 或 switch 出口
int CodeGen::genSwitch(const std::vector<CaseLabel>& cases) {
    int r = gv();
    for (const CaseLabel& c : cases) {
        if (c.value >= INT32_MIN && c.value <= INT32_MAX) {
            asm_.aluImm(ALU_CMP, r, static_cast<int32_t>(c.value));
        } else {
            int t = getReg();
            asm_.movImm(t, c.value);
            asm_.alu(ALU_CMP, r, t);
        }
        asm_.patchRel32(asm_.jcc32(CC_E), c.addr);
    }
    vpop();
    return gjmp(0);
}

void CodeGen::genReturn(bool hasValue) {
    if (hasValue) {
        loadInto(vstack_.size() - 1, RAX);
        vpop();
    }
    retChain_ = gjmp(retChain_);
}

// 函数调用（tcc 的 gfunc_call）。
//
// 做法：先在栈上开出“出参区”，把每个实参按 8 字节写到 [rsp + 8*i]，
// 再把前几个参数从出参区读进参数寄存器，最后 call。
// 先全部写入内存再读回寄存器，可以避免“装入第 2 个参数时把已装好的第 1 个参数
// 所在寄存器挤掉”的问题，代码也最简单。
//
//   Win64：出参区至少 4 项（影子空间），参数 i 在 [rsp+8*i]，前 4 个再读入 rcx/rdx/r8/r9。
//   System V：参数 i>=6 在 [rsp+8*(i-6)]；前 6 个临时放在它们之后，再读入 rdi/rsi/rdx/rcx/r8/r9。
void CodeGen::genCall(int nargs, const TypePtr& retType) {
    needCode();
    size_t fi = vstack_.size() - static_cast<size_t>(nargs) - 1;
    // 我们可分配的寄存器都是“调用者保存”的，被调函数可以随意破坏它们：
    // 所以值栈中（除了本次调用的函数与实参之外）所有在寄存器中的值都要先溢出。
    saveRegs(static_cast<size_t>(nargs) + 1);

    int nreg = std::min(nargs, kNumArgRegs);
    int nstackArgs = nargs - nreg;
    int slots = kWin64 ? std::max(nargs, 4) : nargs;
    slots = alignTo(slots, 2); // 保持 rsp 16 字节对齐
    auto argOffset = [&](int i) {
        if (kWin64) return 8 * i;
        return i < kNumArgRegs ? 8 * (nstackArgs + i) : 8 * (i - kNumArgRegs);
    };

    if (slots) linker_.text.write32(asm_.subRsp32(), static_cast<uint32_t>(8 * slots));
    for (int i = 0; i < nargs; ++i) {
        size_t idx = fi + 1 + static_cast<size_t>(i);
        if (!vstack_[idx].type->isScalar()) errorAt(loc, "暂不支持按值传递该类型的参数");
        int r = gvAt(idx);
        asm_.store(r, RSP, argOffset(i), 8);
        // 值已经写进出参区，释放它占用的寄存器
        vstack_[idx] = SValue{vstack_[idx].type, VKind::Const};
    }

    SValue fn = vstack_[fi];
    bool direct = fn.kind == VKind::Const && !fn.lval && fn.sym >= 0;
    if (!direct) loadInto(fi, R10); // 间接调用：函数地址放在 r10（不是参数寄存器）
    for (int i = 0; i < nreg; ++i) asm_.load(kArgRegs[i], RSP, argOffset(i), 8, true);
    if (!kWin64) asm_.movImm(RAX, 0); // System V 变参函数约定：al = 使用的向量寄存器个数
    if (direct) {
        size_t p = asm_.call32();
        // call 的 rel32 同样相对于下一条指令，加数为 -4（ELF 中的 R_X86_64_PLT32 也是如此）
        linker_.addReloc(SecKind::Text, p, fn.sym, RelType::PC32, fn.c - 4);
    } else {
        asm_.callReg(R10);
    }
    if (slots) asm_.aluImm(ALU_ADD, RSP, 8 * slots);

    vstack_.resize(fi);
    if (retType->isVoid()) {
        vpushi(0, tyVoid());
        return;
    }
    SValue res;
    res.type = retType;
    res.kind = VKind::Reg;
    res.reg = RAX;
    vpush(res);
    // ABI 只保证返回值的低位有效（例如返回 int 时 rax 高 32 位是未定义的），
    // 而我们要求寄存器中的值总是规范化的 64 位数，所以要扩展一次。
    if (retType->size < 8) asm_.extend(RAX, retType->size, retType->isUnsigned);
}

void CodeGen::genEpilog() {
    // 函数末尾没有 return 时返回 0（C99 对 main 的要求；对其他函数也无害）
    asm_.movImm(RAX, 0);
    gsym(retChain_);
    asm_.leave();
    asm_.ret();
    // Win64 与 System V 都要求 call 指令处 rsp 16 字节对齐
    int frame = alignTo(-loc_, 16);
    linker_.text.write32(frameSizePos_, static_cast<uint32_t>(frame));
    inFunction_ = false;
}

} // namespace mtcc

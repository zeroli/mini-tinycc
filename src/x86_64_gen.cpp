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
        if (v.lval) errorAt(loc, "内部错误：常量左值");
        asm_.movImm(r, v.c);
        break;
    case VKind::Local:
        if (v.lval) asm_.load(r, RBP, static_cast<int32_t>(v.c), size, uns);
        else asm_.lea(r, RBP, static_cast<int32_t>(v.c)); // 局部变量的地址
        break;
    case VKind::Reg:
        if (v.lval) asm_.load(r, v.reg, static_cast<int32_t>(v.c), size, uns);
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
    case VKind::Const: errorAt(loc, "内部错误：不能存入常量");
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
        if (commutative && vstack_[ia].kind == VKind::Const && !vstack_[ia].lval) {
            vswap();
        }
        int r = gvAt(ia);
        const SValue& b = vstack_[ib];
        bool imm = b.kind == VKind::Const && !b.lval && b.c >= INT32_MIN && b.c <= INT32_MAX &&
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

void CodeGen::genProlog() {
    inFunction_ = true;
    loc_ = 0;
    retChain_ = 0;
    asm_.push(RBP);
    asm_.movRR(RBP, RSP);
    // 此时还不知道栈帧多大：先写一个占位的 sub rsp, 0，函数结束时再回填（tcc 也是这么做的）
    frameSizePos_ = asm_.subRsp32();
}

void CodeGen::genReturn() {
    loadInto(vstack_.size() - 1, RAX);
    vpop();
    retChain_ = gjmp(retChain_);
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

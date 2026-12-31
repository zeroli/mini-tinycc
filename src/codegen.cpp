// codegen.cpp —— 值栈管理与平台无关的代码生成（对应 tcc 的 tccgen.c 中的相关部分）
#include "codegen.h"

namespace mtcc {

const int kRegPool[] = {RAX, RCX, RDX, R8, R9, R10, R11};
const int kNumRegPool = static_cast<int>(sizeof(kRegPool) / sizeof(kRegPool[0]));

CodeGen::CodeGen(Linker& linker) : linker_(linker), asm_(linker.text) {}

void CodeGen::reset() {
    vstack_.clear();
    inFunction_ = false;
    loc_ = 0;
}

// ---------------------------------------------------------------------------
// 值栈基本操作
// ---------------------------------------------------------------------------

void CodeGen::vpush(const SValue& v) { vstack_.push_back(v); }

void CodeGen::vpushi(int64_t v, TypePtr type) {
    SValue sv;
    sv.type = std::move(type);
    sv.kind = VKind::Const;
    sv.c = v;
    vpush(sv);
}

void CodeGen::vpushLocal(TypePtr type, int offset) {
    SValue sv;
    sv.type = std::move(type);
    sv.kind = VKind::Local;
    sv.lval = true;
    sv.c = offset;
    vpush(sv);
}

void CodeGen::vpop() { vstack_.pop_back(); }

void CodeGen::vswap() { std::swap(vstack_[vstack_.size() - 1], vstack_[vstack_.size() - 2]); }

// 复制栈顶。注意：复制后两个值栈项可能共享同一个寄存器，
// 所以 gv() 必须保证返回的寄存器是“独占”的（见 gvAt）。
void CodeGen::vdup() {
    SValue v = vtop();
    vpush(v);
}

bool CodeGen::vtopIsConst() const {
    const SValue& v = vstack_.back();
    return v.kind == VKind::Const && !v.lval;
}

// ---------------------------------------------------------------------------
// 寄存器分配
// ---------------------------------------------------------------------------

int CodeGen::refCount(int r) const {
    int n = 0;
    for (auto& v : vstack_)
        if (v.kind == VKind::Reg && v.reg == r) ++n;
    return n;
}

int CodeGen::getReg() {
    for (int i = 0; i < kNumRegPool; ++i)
        if (refCount(kRegPool[i]) == 0) return kRegPool[i];
    // 没有空闲寄存器：溢出值栈中最靠底部的那个寄存器（它最晚才会被用到）
    for (auto& v : vstack_) {
        if (v.kind == VKind::Reg) {
            int r = v.reg;
            saveReg(r);
            return r;
        }
    }
    errorAt(loc, "内部错误：寄存器耗尽");
}

// 把寄存器 r 的内容存入一个新的栈槽，并修改所有引用 r 的值栈项
void CodeGen::saveReg(int r) {
    needCode();
    int slot = allocLocal(8, 8);
    asm_.store(r, RBP, slot, 8);
    for (auto& v : vstack_) {
        if (v.kind != VKind::Reg || v.reg != r) continue;
        if (v.lval) {
            // 寄存器里是一个地址：变成“地址保存在栈槽里”的 LLocal，偏移 c 保持不变
            v.kind = VKind::LLocal;
            v.slot = slot;
        } else {
            // 寄存器里是一个值：变成栈槽这个局部左值
            v.kind = VKind::Local;
            v.lval = true;
            v.c = slot;
        }
        v.reg = -1;
    }
}

void CodeGen::saveRegs(size_t n) {
    for (size_t i = 0; i + n < vstack_.size(); ++i) {
        if (vstack_[i].kind == VKind::Reg) saveReg(vstack_[i].reg);
    }
}

int CodeGen::gvAt(size_t i) {
    SValue& v = vstack_[i];
    if (v.type->isStructOrUnion()) errorAt(loc, "不能把结构体装入寄存器");
    if (v.kind == VKind::Reg && !v.lval && refCount(v.reg) == 1) return v.reg;
    needCode();
    int r;
    if (v.kind == VKind::Reg && refCount(v.reg) == 1) r = v.reg; // 复用地址寄存器
    else r = getReg(); // 注意：getReg 可能溢出，从而改变 vstack_[i]
    load(r, vstack_[i]);
    SValue& nv = vstack_[i];
    nv.kind = VKind::Reg;
    nv.lval = false;
    nv.reg = r;
    nv.c = 0;
    return r;
}

void CodeGen::loadInto(size_t i, int r) {
    SValue& v = vstack_[i];
    if (v.kind == VKind::Reg && !v.lval && v.reg == r && refCount(r) == 1) return;
    needCode();
    bool own = v.kind == VKind::Reg && v.reg == r;
    if (refCount(r) > (own ? 1 : 0)) saveReg(r);
    load(r, vstack_[i]);
    SValue& nv = vstack_[i];
    nv.kind = VKind::Reg;
    nv.lval = false;
    nv.reg = r;
    nv.c = 0;
}

int CodeGen::allocLocal(int size, int align) {
    if (align < 1) align = 1;
    loc_ = -alignTo(-loc_ + size, align);
    return loc_;
}

// ---------------------------------------------------------------------------
// 类型转换（tcc 的 gen_cast）
// ---------------------------------------------------------------------------

// 把 64 位常量截断/扩展为类型 t 的表示
static int64_t normalizeConst(int64_t v, const TypePtr& t) {
    switch (t->size) {
    case 1: return t->isUnsigned ? static_cast<int64_t>(static_cast<uint8_t>(v)) : static_cast<int8_t>(v);
    case 2: return t->isUnsigned ? static_cast<int64_t>(static_cast<uint16_t>(v)) : static_cast<int16_t>(v);
    case 4: return t->isUnsigned ? static_cast<int64_t>(static_cast<uint32_t>(v)) : static_cast<int32_t>(v);
    default: return v;
    }
}

void CodeGen::genCast(const TypePtr& t) {
    SValue& v = vtop();
    TypePtr from = v.type;
    if (t->isVoid()) {
        v.type = t;
        return;
    }
    if (!t->isScalar() || !from->isScalar()) {
        if (sameType(from, t)) return;
        errorAt(loc, "无法把 '" + typeToString(from) + "' 转换为 '" + typeToString(t) + "'");
    }
    if (v.kind == VKind::Const && !v.lval) {
        v.c = normalizeConst(v.c, t);
        v.type = t;
        return;
    }
    bool sameRepr = from->size == t->size && from->isUnsigned == t->isUnsigned;
    if (sameRepr) { // 表示完全相同：只改类型（左值也可以）
        v.type = t;
        return;
    }
    // 下面要看寄存器中的“规范化”值：先按原类型装入
    int r = gv();
    // 寄存器中的值已按 from 规范化（符号/零扩展到 64 位）。
    // 目标是 64 位，或者是更宽的类型且不是“有符号 → 无符号”，那么无需任何指令。
    bool noop = t->size == 8 || (t->size > from->size && !(t->isUnsigned && !from->isUnsigned));
    if (!noop) asm_.extend(r, t->size, t->isUnsigned);
    vtop().type = t;
}

// ---------------------------------------------------------------------------
// 赋值（tcc 的 vstore）
// ---------------------------------------------------------------------------

void CodeGen::vstore() {
    size_t id = vstack_.size() - 2;
    if (!vstack_[id].lval) errorAt(loc, "赋值号左边不是左值");
    TypePtr dt = vstack_[id].type;
    genCast(dt);  // 先把右值转换为左值的类型
    int r = gv(); // 右值装入寄存器
    store(r, vstack_[id]);
    vtop().type = dt;
    vstack_.erase(vstack_.begin() + static_cast<long>(id)); // 弹出左值，只留下结果
}

// ---------------------------------------------------------------------------
// 二元运算（tcc 的 gen_op）
// ---------------------------------------------------------------------------

static bool isCompareOp(TK op) {
    return op == TK::Eq || op == TK::Ne || op == TK::Lt || op == TK::Le || op == TK::Gt || op == TK::Ge;
}

// 两个操作数都是常量：直接在编译期算出结果（tcc 的 gen_opic）
void CodeGen::foldConst(TK op) {
    SValue& a = vstack_[vstack_.size() - 2];
    SValue& b = vtop();
    const TypePtr& t = a.type;
    bool u = t->isUnsigned;
    int64_t x = a.c, y = b.c, r = 0;
    uint64_t ux = static_cast<uint64_t>(x), uy = static_cast<uint64_t>(y);
    switch (op) {
    case TK::Plus: r = static_cast<int64_t>(ux + uy); break;
    case TK::Minus: r = static_cast<int64_t>(ux - uy); break;
    case TK::Star: r = static_cast<int64_t>(ux * uy); break;
    case TK::Slash:
    case TK::Percent:
        if (y == 0) errorAt(loc, "除以零");
        if (u) r = static_cast<int64_t>(op == TK::Slash ? ux / uy : ux % uy);
        else if (y == -1) r = op == TK::Slash ? static_cast<int64_t>(0 - ux) : 0; // 避免 INT64_MIN / -1 溢出
        else r = op == TK::Slash ? x / y : x % y;
        break;
    case TK::Amp: r = x & y; break;
    case TK::Or: r = x | y; break;
    case TK::Xor: r = x ^ y; break;
    case TK::Shl: r = static_cast<int64_t>(ux << (y & 63)); break;
    case TK::Shr: r = u ? static_cast<int64_t>(ux >> (y & 63)) : x >> (y & 63); break;
    case TK::Eq: r = x == y; break;
    case TK::Ne: r = x != y; break;
    case TK::Lt: r = u ? ux < uy : x < y; break;
    case TK::Le: r = u ? ux <= uy : x <= y; break;
    case TK::Gt: r = u ? ux > uy : x > y; break;
    case TK::Ge: r = u ? ux >= uy : x >= y; break;
    default: errorAt(loc, "内部错误：未知运算符");
    }
    vpop();
    SValue& res = vtop();
    if (isCompareOp(op)) {
        res.type = tyInt();
        res.c = r;
    } else {
        res.c = normalizeConst(r, t);
    }
}

void CodeGen::genOp(TK op) {
    SValue& a = vstack_[vstack_.size() - 2];
    SValue& b = vtop();
    if (!a.type->isInteger() || !b.type->isInteger())
        errorAt(loc, "运算符的操作数类型无效：'" + typeToString(a.type) + "' 与 '" + typeToString(b.type) + "'");

    // 确定运算类型：移位以左操作数（提升后）为准，其余用寻常算术转换
    TypePtr t;
    if (op == TK::Shl || op == TK::Shr) t = integerPromote(a.type);
    else t = usualArithConv(a.type, b.type);
    TypePtr rt = op == TK::Shl || op == TK::Shr ? integerPromote(b.type) : t;

    // 把两个操作数都转换为运算类型
    genCast(rt);
    vswap();
    genCast(t);
    vswap();

    if (foldConstants && vstack_[vstack_.size() - 2].kind == VKind::Const &&
        !vstack_[vstack_.size() - 2].lval && vtopIsConst()) {
        foldConst(op);
        return;
    }
    genOpInt(op);
    if (isCompareOp(op)) vtop().type = tyInt();
}

} // namespace mtcc

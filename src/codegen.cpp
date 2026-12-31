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

// 标志位不能“跨指令”保存：压入新值之前，必须先把栈顶的比较结果/跳转链物化到寄存器中，
// 否则后续生成的指令会破坏标志位（tcc 的 vsetc 中有同样的检查）。
void CodeGen::vpush(const SValue& v) {
    if (!vstack_.empty() && isFlagLike(vstack_.size() - 1)) gv();
    vstack_.push_back(v);
}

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

void CodeGen::vpushSym(TypePtr type, int sym) {
    SValue sv;
    sv.type = std::move(type);
    sv.kind = VKind::Const;
    sv.sym = sym;
    vpush(sv);
}

void CodeGen::vpushGlobal(TypePtr type, int sym) {
    SValue sv;
    sv.type = std::move(type);
    sv.kind = VKind::Const;
    sv.sym = sym;
    // 数组的“值”就是它的地址，不是左值（与局部数组一致）
    sv.lval = !sv.type->isArray();
    vpush(sv);
}

// 把局部变量区 [rbp+off, rbp+off+size) 清零（带初始化列表的局部数组先整体清零，
// 再逐个写入给出的元素；tcc 在这里调用 memset）
void CodeGen::genZeroLocal(int off, int size) {
    needCode();
    int r = getReg();
    asm_.movImm(r, 0);
    int i = 0;
    for (int n : {8, 4, 2, 1})
        for (; i + n <= size; i += n) asm_.store(r, RBP, off + i, n);
}

// 丢弃一个跳转链值时，链上的跳转仍然存在于代码中，必须把它们回填到当前位置
// （否则 rel32 里存的是链表指针，会跳到错误的地方）。tcc 的 vpop 也这样做。
void CodeGen::vpop() {
    SValue& v = vtop();
    if (v.kind == VKind::Jmp || v.kind == VKind::JmpI) gsym(static_cast<int>(v.c));
    vstack_.pop_back();
}

void CodeGen::vswap() {
    if (isFlagLike(vstack_.size() - 1)) gv();
    std::swap(vstack_[vstack_.size() - 1], vstack_[vstack_.size() - 2]);
}

// 复制栈顶。注意：复制后两个值栈项可能共享同一个寄存器，
// 所以 gv() 必须保证返回的寄存器是“独占”的（见 gvAt）。
void CodeGen::vdup() {
    SValue v = vtop();
    vpush(v);
}

bool CodeGen::vtopIsConst() const {
    const SValue& v = vstack_.back();
    return v.kind == VKind::Const && !v.lval && v.sym < 0;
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
        if (isFlagLike(i)) gvAt(i);
        if (vstack_[i].kind == VKind::Reg) saveReg(vstack_[i].reg);
    }
}

int CodeGen::gvAt(size_t i) {
    SValue& v = vstack_[i];
    if (v.type->isStructOrUnion()) errorAt(loc, "不能把结构体装入寄存器");
    if (v.kind == VKind::Reg && !v.lval && v.c == 0 && refCount(v.reg) == 1) return v.reg;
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
    if (v.kind == VKind::Reg && !v.lval && v.c == 0 && v.reg == r && refCount(r) == 1) return;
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

void CodeGen::vstoreSlot(int slot) {
    int r = gv();
    asm_.store(r, RBP, slot, 8);
    vpop();
}

// ---------------------------------------------------------------------------
// 跳转链表
//
// 向前跳转的目标在生成跳转时还不知道。tcc 的做法非常巧妙：把尚未回填的跳转
// 串成一个链表，“next 指针”就存放在跳转指令自己的 rel32 字段里，0 表示链表结束。
// 目标确定后，gsym() 沿着链表把每个 rel32 改写为真正的相对位移。
// ---------------------------------------------------------------------------

int CodeGen::gjmp(int chain) {
    needCode();
    size_t p = asm_.jmp32();
    linker_.text.write32(p, static_cast<uint32_t>(chain));
    return static_cast<int>(p);
}

int CodeGen::gjcc(int cc, int chain) {
    needCode();
    size_t p = asm_.jcc32(cc);
    linker_.text.write32(p, static_cast<uint32_t>(chain));
    return static_cast<int>(p);
}

void CodeGen::gjmpAddr(size_t addr) {
    needCode();
    size_t p = asm_.jmp32();
    asm_.patchRel32(p, addr);
}

void CodeGen::gsymAddr(int chain, size_t addr) {
    while (chain) {
        int next = static_cast<int>(linker_.text.read32(static_cast<size_t>(chain)));
        asm_.patchRel32(static_cast<size_t>(chain), addr);
        chain = next;
    }
}

int CodeGen::jmpAppend(int chain, int t) {
    if (!chain) return t;
    int p = chain;
    for (;;) {
        int next = static_cast<int>(linker_.text.read32(static_cast<size_t>(p)));
        if (!next) break;
        p = next;
    }
    linker_.text.write32(static_cast<size_t>(p), static_cast<uint32_t>(t));
    return chain;
}

void CodeGen::vpushJmp(VKind kind, int chain) {
    SValue sv;
    sv.type = tyInt();
    if (!chain) {
        // 链表为空：根本没有跳转，值是确定的
        sv.kind = VKind::Const;
        sv.c = kind == VKind::JmpI ? 1 : 0;
    } else {
        sv.kind = kind;
        sv.c = chain;
    }
    vpush(sv);
}

int CodeGen::genTest(bool jumpIfFalse, int chain) {
    SValue& v = vtop();
    if (v.kind == VKind::Cmp) {
        int cc = static_cast<int>(v.c);
        if (jumpIfFalse) cc ^= 1; // 条件取反：只需翻转条件码最低位
        vstack_.pop_back();
        return gjcc(cc, chain);
    }
    if (v.kind == VKind::Jmp || v.kind == VKind::JmpI) {
        bool jumpsMeanTrue = v.kind == VKind::Jmp;
        int t = static_cast<int>(v.c);
        vstack_.pop_back();
        if (jumpsMeanTrue != jumpIfFalse) {
            // 已有的跳转恰好就是我们想要的方向：直接把两个链表连起来
            return jmpAppend(chain, t);
        }
        // 方向相反：顺序执行的情况才需要跳转，而已有跳转的目标就是这里
        int nt = gjmp(chain);
        gsym(t);
        return nt;
    }
    if (v.kind == VKind::Const && !v.lval && v.sym < 0) {
        bool truth = v.c != 0;
        vstack_.pop_back();
        if (truth != jumpIfFalse) return gjmp(chain); // 条件恒成立：无条件跳转
        return chain;                                 // 条件恒不成立：什么也不生成
    }
    if (!v.type->isScalar() && !v.type->isArray()) errorAt(loc, "条件表达式需要标量类型");
    int r = gv();
    asm_.test(r, r);
    SValue& nv = vtop();
    nv.kind = VKind::Cmp;
    nv.c = CC_NE;
    return genTest(jumpIfFalse, chain);
}

void CodeGen::genLogicalNot() {
    SValue& v = vtop();
    if (v.kind == VKind::Cmp) {
        v.c ^= 1;
    } else if (v.kind == VKind::Jmp) {
        v.kind = VKind::JmpI;
    } else if (v.kind == VKind::JmpI) {
        v.kind = VKind::Jmp;
    } else {
        vpushi(0, tyInt());
        genOp(TK::Eq);
    }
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
    decay();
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
    if (v.kind == VKind::Const && !v.lval && v.sym < 0) {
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
    if (dt->isStructOrUnion()) {
        storeStruct();
        return;
    }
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
    decayAt(vstack_.size() - 2);
    decay();
    if (vstack_[vstack_.size() - 2].type->isPtr() || vtop().type->isPtr()) {
        genOpPtr(op);
        return;
    }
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
        !vstack_[vstack_.size() - 2].lval && vstack_[vstack_.size() - 2].sym < 0 && vtopIsConst()) {
        foldConst(op);
        return;
    }
    genOpInt(op);
    if (isCompareOp(op)) vtop().type = tyInt();
}

// 指针参与的运算（tcc 的 gen_op 中 VT_PTR 分支）：
//   p + n / p - n  → 地址加减 n * sizeof(*p)
//   p - q          → (地址差) / sizeof(*p)，类型为 long（ptrdiff_t）
//   p < q, p == 0  → 按 64 位无符号数比较
void CodeGen::genOpPtr(TK op) {
    size_t ia = vstack_.size() - 2;
    TypePtr ta = vstack_[ia].type, tb = vtop().type;
    bool pa = ta->isPtr(), pb = tb->isPtr();

    if (isCompareOp(op)) {
        if ((!pa && !ta->isInteger()) || (!pb && !tb->isInteger()))
            errorAt(loc, "无效的指针比较");
        genCast(tyULong());
        vswap();
        genCast(tyULong());
        vswap();
        if (foldConstants && vstack_[ia].kind == VKind::Const && !vstack_[ia].lval &&
            vstack_[ia].sym < 0 && vtopIsConst()) {
            foldConst(op);
        } else {
            genOpInt(op);
        }
        vtop().type = tyInt();
        return;
    }

    auto elemSize = [&](const TypePtr& p) {
        const TypePtr& e = p->base;
        if (e->isVoid() || e->isFunc() || e->size <= 0)
            errorAt(loc, "不能对 '" + typeToString(p) + "' 做指针算术运算");
        return static_cast<int64_t>(e->size);
    };

    if (op == TK::Minus && pa && pb) {
        if (!sameType(ta->base, tb->base)) errorAt(loc, "两个指针指向的类型不同，不能相减");
        int64_t sz = elemSize(ta);
        genCast(tyLong());
        vswap();
        genCast(tyLong());
        vswap();
        genOp(TK::Minus);
        vpushi(sz, tyLong());
        genOp(TK::Slash);
        return;
    }

    if ((op == TK::Plus || op == TK::Minus) && pa != pb) {
        if (pb) {
            if (op == TK::Minus) errorAt(loc, "整数不能减去指针");
            vswap(); // 统一成 指针 + 整数
        }
        TypePtr pt = vstack_[ia].type;
        if (!vtop().type->isInteger()) errorAt(loc, "指针只能与整数相加减");
        int64_t sz = elemSize(pt);
        genCast(tyLong());
        if (vtopIsConst()) {
            int64_t k = vtop().c * sz;
            SValue& p = vstack_[ia];
            // 地址常量 + 常量偏移：直接折叠进 c（符号地址 sym+c 总是折叠，这样
            // &arr[2] 这类表达式在全局初始化中仍然是“常量”）
            if (p.kind == VKind::Const && !p.lval && (foldConstants || p.sym >= 0)) {
                p.c += op == TK::Plus ? k : -k;
                vpop();
                return;
            }
            vtop().c = k;
        } else if (sz != 1) {
            vpushi(sz, tyLong());
            genOp(TK::Star);
        }
        genOpInt(op);
        vtop().type = pt;
        return;
    }
    errorAt(loc, "运算符的操作数类型无效：'" + typeToString(ta) + "' 与 '" + typeToString(tb) + "'");
}

// ---------------------------------------------------------------------------
// 指针与数组
// ---------------------------------------------------------------------------

void CodeGen::decayAt(size_t i) {
    SValue& v = vstack_[i];
    if (v.type->isArray()) v.type = pointerTo(v.type->base);
}

void CodeGen::genAddrOf() {
    SValue& v = vtop();
    if (!v.lval) errorAt(loc, "只能对左值取地址");
    TypePtr pt = pointerTo(v.type);
    if (v.kind == VKind::LLocal) {
        // 地址被溢出到了栈槽里：取回来即可
        int r = getReg();
        SValue& nv = vtop();
        asm_.load(r, RBP, nv.slot, 8, true);
        nv.kind = VKind::Reg;
        nv.reg = r;
    }
    SValue& nv = vtop();
    nv.lval = false; // Local → rbp+c；Reg → reg+c；Const+sym → sym+c
    nv.type = pt;
    if (nv.kind == VKind::Reg && nv.c != 0) gv(); // 保持“非左值寄存器的 c 为 0”
}

void CodeGen::genDeref() {
    decay();
    SValue& v = vtop();
    if (!v.type->isPtr()) errorAt(loc, "'*' 的操作数不是指针：'" + typeToString(v.type) + "'");
    TypePtr bt = v.type->base;
    if (bt->isVoid()) errorAt(loc, "不能解引用 void 指针");
    // 指针值若本身在内存里（左值）或是一个普通整数常量，先装入寄存器；
    // 若它已是“地址”形式（rbp+c、reg、sym+c），直接加上左值标记即可，一条指令都不用生成。
    if (v.lval || isFlagLike(vstack_.size() - 1) || (v.kind == VKind::Const && v.sym < 0)) gv();
    SValue& nv = vtop();
    nv.type = bt;
    nv.lval = true;
    // 数组左值的“值”就是它的地址
    if (bt->isArray()) nv.lval = false;
}

// ---------------------------------------------------------------------------
// 结构体
// ---------------------------------------------------------------------------

// 把第 i 项（一个左值）的地址装入寄存器，返回寄存器号。该项变为“地址值”。
int CodeGen::gvAddr(size_t i) {
    if (vstack_[i].kind == VKind::LLocal) {
        int r = getReg();
        SValue& v = vstack_[i];
        asm_.load(r, RBP, v.slot, 8, true);
        v.kind = VKind::Reg;
        v.reg = r;
    }
    SValue& v = vstack_[i];
    v.lval = false;
    v.type = pointerTo(v.type); // 以指针类型装入（gvAt 不接受结构体类型）
    return gvAt(i);
}

// s.m（tcc 中 unary() 的 '.' 分支）：成员的地址 = 结构体地址 + 成员偏移。
// 结构体左值的三种地址形式 rbp+c、reg+c、sym+c 都只需把偏移加到 c 上 ——
// 访问成员通常不需要生成任何指令，偏移最终会编码进 mov 的位移字段。
void CodeGen::genMember(const Member& m) {
    SValue& v = vtop();
    if (!v.lval) errorAt(loc, "暂不支持访问非左值结构体的成员");
    if (v.kind == VKind::LLocal) {
        int r = getReg();
        SValue& nv = vtop();
        asm_.load(r, RBP, nv.slot, 8, true);
        nv.kind = VKind::Reg;
        nv.reg = r;
    }
    SValue& nv = vtop();
    nv.c += m.offset;
    nv.type = m.type;
    if (m.type->isArray()) { // 数组成员的“值”是它的地址
        nv.lval = false;
        if (nv.kind == VKind::Reg && nv.c != 0) gv();
    }
}

// 结构体赋值 a = b：按 8/4/2/1 字节分块，经一个临时寄存器从源地址拷贝到目标地址。
// （tcc 在结构体较大时调用 memmove，这里总是内联展开。）
// 结果是目标左值本身，所以 a = b = c 也能工作。
void CodeGen::storeStruct() {
    size_t id = vstack_.size() - 2, is = vstack_.size() - 1;
    TypePtr dt = vstack_[id].type;
    if (!sameType(dt, vstack_[is].type))
        errorAt(loc, "无法把 '" + typeToString(vstack_[is].type) + "' 赋值给 '" + typeToString(dt) + "'");
    if (!vstack_[is].lval) errorAt(loc, "暂不支持非左值的结构体");
    needCode();
    saveRegs(2); // 保证下面有足够的空闲寄存器，三个寄存器互不挤占
    int rs = gvAddr(is);
    int rd = gvAddr(id);
    int rt = getReg();
    int size = dt->size, off = 0;
    for (int n : {8, 4, 2, 1}) {
        for (; off + n <= size; off += n) {
            asm_.load(rt, rs, off, n, true);
            asm_.store(rt, rd, off, n);
        }
    }
    vstack_.pop_back();
    SValue& res = vtop(); // 目标地址在寄存器 rd 中
    res.type = dt;
    res.lval = true;
}

CodeGen::Snapshot CodeGen::snapshot() const {
    Snapshot s;
    s.textSize = linker_.text.size();
    s.dataSize = linker_.data.size();
    s.nrelocs = linker_.relocs().size();
    s.vstack = vstack_;
    s.inFunction = inFunction_;
    s.loc = loc_;
    return s;
}

void CodeGen::restore(const Snapshot& s) {
    linker_.text.resize(s.textSize);
    linker_.data.resize(s.dataSize);
    linker_.truncateRelocs(s.nrelocs);
    vstack_ = s.vstack;
    inFunction_ = s.inFunction;
    loc_ = s.loc;
}

} // namespace mtcc

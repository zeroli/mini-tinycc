// codegen.h —— 值栈（vstack）与代码生成器
//
// 这是 tcc 最精华的部分。tcc 没有 AST：语法分析器每识别出一个操作数，
// 就把描述它的 SValue 压入值栈；每识别出一个运算符，就调用 gen_op()
// 对栈顶的两个 SValue 生成代码，并把结果（又是一个 SValue）留在栈顶。
//
// SValue 描述“值在哪里”，而不是“值是多少”：
//   Const  —— 编译期常量（或全局符号的地址）
//   Local  —— 栈帧中 rbp+c 处的地址
//   Reg    —— 在某个寄存器里
//   LLocal —— 一个被溢出到栈上的“地址”（tcc 的 VT_LLOCAL）
// 再加上 lval 标志：为 true 时，表示值是“位于上述地址处的内存”，即左值。
//
// 值只有在真正需要时才通过 gv() 装入寄存器（延迟加载），
// 所以 `x + 1` 会被编译成 `mov eax,[rbp-4]; add rax,1`，而不是先把 1 装进寄存器。
//
// 与 tcc 一样，CodeGen 的成员函数分布在两个文件里：
//   codegen.cpp    —— 平台无关部分（对应 tccgen.c 中的 vpush/gv/gen_op/gen_cast…）
//   x86_64_gen.cpp —— x86-64 相关部分（对应 x86_64-gen.c 中的 load/store/gen_opi/gfunc_prolog…）
#pragma once

#include <cstdint>
#include <vector>

#include "diag.h"
#include "linker.h"
#include "token.h"
#include "types.h"
#include "x86_64_asm.h"

namespace mtcc {

enum class VKind {
    Const,  // c 是常量值
    Local,  // 地址 rbp + c
    Reg,    // 值在寄存器 reg 中；若 lval，则地址是 reg + c
    LLocal, // 地址保存在栈槽 rbp + slot 中；值位于 该地址 + c（总是 lval）
    Cmp,    // 值在 CPU 标志位中：条件码 c 成立为 1，否则为 0（tcc 的 VT_CMP）
    Jmp,    // 跳转链 c 中的跳转若发生则值为 1，顺序执行下来则为 0（tcc 的 VT_JMP）
    JmpI,   // 与 Jmp 相反：跳转发生为 0，顺序执行为 1（tcc 的 VT_JMPI）
};

struct SValue {
    TypePtr type;
    VKind kind = VKind::Const;
    bool lval = false;
    int reg = -1;
    int64_t c = 0;
    int slot = 0;
    // >= 0 时表示“链接器符号 sym 的地址 + c”（只与 Const 搭配，tcc 的 VT_CONST|VT_SYM）。
    // 它的值要到重定位时才知道，所以不能参与常量折叠。
    int sym = -1;
};

class CodeGen {
public:
    explicit CodeGen(Linker& linker);

    // 开始编译新的翻译单元前清空状态（上一次编译可能因错误而中途退出）
    void reset();

    // 当前源码位置（由语法分析器维护），用于报错
    SourceLoc loc;
    // 是否做常量折叠。关闭后 1+2 也会生成真正的加法指令，便于测试代码生成。
    bool foldConstants = true;

    // ------------------------------------------------------------------
    // 值栈操作（codegen.cpp）
    // ------------------------------------------------------------------
    void vpush(const SValue& v);
    void vpushi(int64_t v, TypePtr type);        // 压入整数常量
    void vpushLocal(TypePtr type, int offset);   // 压入局部变量（左值）
    void vpushSym(TypePtr type, int sym);        // 压入链接器符号（函数名）
    void vpushGlobal(TypePtr type, int sym);     // 压入全局变量（Const+sym 左值：地址在 sym）
    void genZeroLocal(int off, int size);        // 把一段局部变量区清零
    void vpop();
    void vswap();
    void vdup();
    SValue& vtop() { return vstack_.back(); }
    size_t vsize() const { return vstack_.size(); }
    SValue& vat(size_t i) { return vstack_[i]; }

    // 把栈顶装入一个“独占”的寄存器并返回寄存器号（tcc 的 gv）
    int gv() { return gvAt(vstack_.size() - 1); }
    int gvAt(size_t i);
    // 把第 i 项强制装入指定寄存器 r
    void loadInto(size_t i, int r);
    // 溢出所有寄存器中的值（栈顶 n 项除外），用于函数调用前等场合（tcc 的 save_regs）
    void saveRegs(size_t n);

    // 对栈顶两项做二元运算，结果留在栈顶（tcc 的 gen_op）
    void genOp(TK op);
    // 赋值：把栈顶的值存入次栈顶的左值，弹出左值，结果（赋值表达式的值）留在栈顶（tcc 的 vstore）
    void vstore();
    // 把栈顶转换为类型 t（tcc 的 gen_cast）
    void genCast(const TypePtr& t);
    // 逻辑非 !x：对比较结果只需翻转条件码，不生成任何指令
    void genLogicalNot();
    // 取地址 &x：把栈顶左值变成指向它的指针（tcc 中 unary() 的 '&' 分支）
    void genAddrOf();
    // 解引用 *p：把栈顶指针变成它所指向的左值（tcc 的 indir）
    void genDeref();
    // 数组类型的值退化为指向首元素的指针（值本身就是地址，只需改类型）
    void decayAt(size_t i);
    void decay() { decayAt(vstack_.size() - 1); }
    // 访问结构体成员 s.m：栈顶结构体左值变为成员左值
    void genMember(const Member& m);
    // 栈顶是一个常量吗（不含符号地址、非左值）
    bool vtopIsConst() const;
    // 弹出栈顶，按 8 字节存入栈槽 slot（条件表达式 ?: 用）
    void vstoreSlot(int slot);

    // ------------------------------------------------------------------
    // 条件与跳转（跳转链表，见 docs/step07）
    // ------------------------------------------------------------------
    // 弹出栈顶并生成条件跳转：jumpIfFalse 为真时“值为假则跳转”，否则“值为真则跳转”。
    // 新的跳转被挂到链表 chain 上，返回新的链表头（tcc 的 gvtst）
    int genTest(bool jumpIfFalse, int chain);
    // 生成一个无条件跳转并挂到链表上（tcc 的 gjmp）
    int gjmp(int chain);
    // 生成跳到已知地址 addr 的跳转（向后跳转，tcc 的 gjmp_addr）
    void gjmpAddr(size_t addr);
    // 把链表中所有跳转的目标回填为当前位置 / 指定地址（tcc 的 gsym / gsym_addr）
    void gsym(int chain) { gsymAddr(chain, asm_.pos()); }
    void gsymAddr(int chain, size_t addr);
    // 把链表 t 接到链表 chain 的末尾
    int jmpAppend(int chain, int t);
    // 压入一个跳转链值（Jmp / JmpI）
    void vpushJmp(VKind kind, int chain);
    // switch 分派：弹出栈顶（switch 的值），依次与每个 case 比较，相等则跳到对应地址。
    // 返回“没有任何 case 匹配”时的跳转链。
    struct CaseLabel {
        int64_t value;
        size_t addr;
    };
    int genSwitch(const std::vector<CaseLabel>& cases);
    // 当前代码位置（tcc 的 ind）
    size_t ind() const { return asm_.pos(); }

    // ------------------------------------------------------------------
    // 函数与语句级代码生成（x86_64_gen.cpp）
    // ------------------------------------------------------------------
    // 函数序言：push rbp; mov rbp,rsp; sub rsp,N（N 稍后回填）。
    // 同时把寄存器传入的参数保存到栈上，返回每个参数相对 rbp 的偏移。
    std::vector<int> genProlog(int nparams);
    // 函数尾声：回填所有 return 跳转、恢复栈帧并返回
    void genEpilog();
    // return 语句：hasValue 时把栈顶（已转换为返回类型）放入 rax，然后跳到尾声
    void genReturn(bool hasValue);
    // 函数调用（tcc 的 gfunc_call）。调用前值栈为 [函数, 实参1, …, 实参n]（实参已转换好类型），
    // 调用后替换为返回值。
    void genCall(int nargs, const TypePtr& retType);
    bool inFunction() const { return inFunction_; }

    // 在栈帧中分配 size 字节（按 align 对齐），返回相对 rbp 的偏移（负数）
    int allocLocal(int size, int align);

    X86Asm& as() { return asm_; }
    Linker& linker() { return linker_; }

    // ------------------------------------------------------------------
    // 代码生成状态的快照与回滚（sizeof 用）
    // sizeof expr 只需要表达式的类型，不应留下任何代码。tcc 用全局开关 nocode_wanted
    // 抑制代码输出；我们采用更直观的办法：照常分析并生成代码，事后整体回滚。
    // ------------------------------------------------------------------
    struct Snapshot {
        size_t textSize = 0;
        size_t dataSize = 0;
        size_t nrelocs = 0;
        std::vector<SValue> vstack;
        bool inFunction = false;
        int loc = 0;
    };
    Snapshot snapshot() const;
    void restore(const Snapshot& s);
    // 无论是否在函数内都允许生成代码（只在可回滚的分析中使用）
    void allowCode() { inFunction_ = true; }

private:
    // ---- 寄存器分配 ----
    int refCount(int r) const;   // 有多少个值栈项正在使用寄存器 r
    int getReg();                // 取得一个空闲寄存器，必要时溢出
    void saveReg(int r);         // 把寄存器 r 溢出到栈上

    // ---- 后端（x86_64_gen.cpp）----
    void load(int r, const SValue& v); // 把 v 的值装入寄存器 r（tcc 的 load）
    void store(int r, const SValue& v); // 把寄存器 r 存入左值 v（tcc 的 store）
    void genOpInt(TK op);              // 整数二元运算（tcc 的 gen_opi）
    void needCode();                   // 需要生成代码时调用：检查是否在函数内

    void foldConst(TK op);
    void genOpPtr(TK op);
    int gvAddr(size_t i);   // 把左值的地址装入寄存器
    void storeStruct();     // 结构体赋值（vstore 的结构体分支）
    int gjcc(int cc, int chain);
    bool isFlagLike(size_t i) const {
        VKind k = vstack_[i].kind;
        return k == VKind::Cmp || k == VKind::Jmp || k == VKind::JmpI;
    }

    Linker& linker_;
    X86Asm asm_;
    std::vector<SValue> vstack_;

    bool inFunction_ = false;
    int loc_ = 0;                // 当前栈帧已分配到的最低偏移（tcc 的 loc）
    size_t frameSizePos_ = 0;    // 序言中 sub rsp, imm32 的立即数位置
    int retChain_ = 0;           // 所有 return 产生的 jmp 组成的跳转链（tcc 的 rsym）
};

// 可分配的寄存器（全部是调用者保存的寄存器，Win64 与 System V 皆然）
extern const int kRegPool[];
extern const int kNumRegPool;

} // namespace mtcc

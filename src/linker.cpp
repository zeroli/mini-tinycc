#include "linker.h"

#include "diag.h"

namespace mtcc {

Linker::Linker() {
    // 占用 text 段的第 0 个字节：跳转链表用 0 表示“链表结束”，
    // 因此任何 rel32 字段都不能位于偏移 0。
    text.emit8(0xCC); // int3
}

int Linker::addSymbol(const std::string& name) {
    auto it = index_.find(name);
    if (it != index_.end()) return it->second;
    int idx = static_cast<int>(syms_.size());
    syms_.push_back(LinkSymbol{name, SecKind::Undef, 0});
    index_[name] = idx;
    return idx;
}

int Linker::addLocalSymbol(const std::string& name) {
    int idx = static_cast<int>(syms_.size());
    syms_.push_back(LinkSymbol{name, SecKind::Undef, 0});
    return idx;
}

int Linker::findSymbol(const std::string& name) const {
    auto it = index_.find(name);
    return it == index_.end() ? -1 : it->second;
}

void Linker::defineSymbol(int idx, SecKind sec, size_t offset) {
    syms_[idx].sec = sec;
    syms_[idx].offset = offset;
}

void Linker::addReloc(SecKind sec, size_t offset, int sym, RelType type, int64_t addend) {
    relocs_.push_back(Reloc{sec, offset, sym, type, addend});
}

void Linker::defineAbsolute(const std::string& name, const void* addr) {
    int idx = addSymbol(name);
    if (syms_[idx].sec != SecKind::Undef) fatalError("符号 '" + name + "' 重复定义");
    syms_[idx].sec = SecKind::Abs;
    syms_[idx].addr = reinterpret_cast<uint64_t>(addr);
}

uint64_t Linker::symbolValue(const LinkSymbol& s) const {
    if (s.sec == SecKind::Abs) return s.addr;
    return reinterpret_cast<uint64_t>(mem_.ptr() + sectionBase(s.sec) + s.offset);
}

// 被引用但没有定义的全局符号，到宿主进程中去找（tcc -run 用 dlsym 做同样的事）。
// 局部符号（static 函数、字符串字面量）不参与按名查找：未定义就是错误。
void Linker::resolveUndefined() {
    for (const Reloc& r : relocs_) {
        LinkSymbol& s = syms_[r.sym];
        if (s.sec != SecKind::Undef) continue;
        void* p = findSymbol(s.name) == r.sym ? host_.lookup(s.name) : nullptr;
        if (!p) fatalError("未定义的符号 '" + s.name + "'");
        s.sec = SecKind::Abs;
        s.addr = reinterpret_cast<uint64_t>(p);
    }
}

// 这条重定位是不是 call rel32 的操作数？（call 的操作码是 E8，紧挨在 rel32 前面。
// 访问全局变量的 RIP 相对寻址指令，rel32 前面是 ModRM 字节，不可能是 E8。）
bool Linker::isCallSite(const Reloc& r) const {
    return r.sec == SecKind::Text && r.type == RelType::PC32 && r.offset > 0 && text.data()[r.offset - 1] == 0xE8;
}

// tcc_relocate 的几个阶段：
//   1. 解析未定义符号：到宿主进程中查找，找不到就是链接错误 “undefined symbol”；
//   2. 为“调用宿主函数”的 call 准备跳板（PLT）；
//   3. 分配内存并拷贝段内容，此时每个符号的最终地址才确定；
//   4. 逐条应用重定位，把地址填进代码中。
//
// 为什么需要跳板？call rel32 只能跳到 ±2GB 以内，而宿主 DLL/共享库中的 printf
// 离我们 VirtualAlloc/mmap 得到的内存可能远得多。tcc 的做法与 ELF 动态链接相同：
// call 先跳到一个近处的 PLT 项，PLT 项再通过 64 位绝对地址间接跳转：
//   plt_printf:  jmp qword ptr [rip+0]   ; FF 25 00 00 00 00
//                dq  <printf 的绝对地址>
void Linker::relocate() {
    if (relocated_) return;
    resolveUndefined();

    // 每个被 call 的 Abs 符号分配一个 16 字节的 PLT 项
    std::unordered_map<int, size_t> plt; // 符号编号 → PLT 项序号
    for (const Reloc& r : relocs_) {
        if (syms_[r.sym].sec == SecKind::Abs && isCallSite(r) && !plt.count(r.sym)) {
            size_t n = plt.size();
            plt[r.sym] = n;
        }
    }

    // 内存布局：[ text | 填充 | data | 填充 | plt ]。三者在同一块内存中，
    // 距离远小于 2GB，所以代码可以用 32 位 RIP 相对寻址访问全局变量和 PLT。
    dataBase_ = (text.size() + 15) & ~static_cast<size_t>(15);
    pltBase_ = (dataBase_ + data.size() + 15) & ~static_cast<size_t>(15);
    ExecMemory mem(pltBase_ + 16 * plt.size());
    std::memcpy(mem.ptr(), text.data(), text.size());
    if (data.size()) std::memcpy(mem.ptr() + dataBase_, data.data(), data.size());
    mem_ = std::move(mem);
    uint8_t* base = mem_.ptr();
    for (const auto& kv : plt) {
        uint8_t* e = base + pltBase_ + 16 * kv.second;
        static const uint8_t jmpRip[6] = {0xFF, 0x25, 0, 0, 0, 0};
        std::memcpy(e, jmpRip, 6);
        uint64_t a = syms_[kv.first].addr;
        std::memcpy(e + 6, &a, 8);
    }

    for (const Reloc& r : relocs_) {
        uint8_t* p = base + sectionBase(r.sec) + r.offset;
        const LinkSymbol& s = syms_[r.sym];
        uint64_t sa = symbolValue(s);
        if (s.sec == SecKind::Abs && isCallSite(r)) sa = reinterpret_cast<uint64_t>(base + pltBase_ + 16 * plt[r.sym]);
        uint64_t v = sa + static_cast<uint64_t>(r.addend);
        if (r.type == RelType::PC32) {
            int64_t rel = static_cast<int64_t>(v - reinterpret_cast<uint64_t>(p));
            if (rel < INT32_MIN || rel > INT32_MAX) {
                // 宿主中的变量无法通过跳板访问（tcc 用 GOT 解决，我们没有实现）
                if (s.sec == SecKind::Abs)
                    fatalError("宿主变量 '" + s.name + "' 距离太远，无法用 32 位 RIP 相对寻址访问（请改用指针）");
                fatalError("重定位超出 32 位范围：'" + s.name + "'");
            }
            int32_t r32 = static_cast<int32_t>(rel);
            std::memcpy(p, &r32, 4);
        } else {
            std::memcpy(p, &v, 8);
        }
    }
    mem_.finalize();
    relocated_ = true;
}

void* Linker::symbolAddress(const std::string& name) const {
    int idx = findSymbol(name);
    if (idx < 0 || !relocated_) return nullptr;
    const LinkSymbol& s = syms_[idx];
    if (s.sec == SecKind::Undef) return nullptr;
    return reinterpret_cast<void*>(symbolValue(s));
}

} // namespace mtcc


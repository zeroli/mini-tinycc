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

// tcc_relocate 的三个阶段：
//   1. 检查所有被引用的符号都已定义（否则就是链接错误 “undefined symbol”）；
//   2. 分配内存并拷贝段内容，此时每个符号的最终地址才确定；
//   3. 逐条应用重定位，把地址填进代码中。
void Linker::relocate() {
    if (relocated_) return;
    for (const Reloc& r : relocs_) {
        if (syms_[r.sym].sec == SecKind::Undef) fatalError("未定义的符号 '" + syms_[r.sym].name + "'");
    }

    // 内存布局：[ text | 填充到 16 字节 | data ]。两者在同一块内存中，
    // 距离远小于 2GB，所以代码可以用 32 位 RIP 相对寻址访问全局变量。
    dataBase_ = (text.size() + 15) & ~static_cast<size_t>(15);
    ExecMemory mem(dataBase_ + data.size());
    std::memcpy(mem.ptr(), text.data(), text.size());
    if (data.size()) std::memcpy(mem.ptr() + dataBase_, data.data(), data.size());
    uint8_t* base = mem.ptr();
    for (const Reloc& r : relocs_) {
        uint8_t* p = base + sectionBase(r.sec) + r.offset;
        const LinkSymbol& s = syms_[r.sym];
        uint64_t sa = reinterpret_cast<uint64_t>(base + sectionBase(s.sec) + s.offset);
        uint64_t v = sa + static_cast<uint64_t>(r.addend);
        if (r.type == RelType::PC32) {
            int64_t rel = static_cast<int64_t>(v - reinterpret_cast<uint64_t>(p));
            if (rel < INT32_MIN || rel > INT32_MAX) fatalError("重定位超出 32 位范围：'" + syms_[r.sym].name + "'");
            int32_t r32 = static_cast<int32_t>(rel);
            std::memcpy(p, &r32, 4);
        } else {
            std::memcpy(p, &v, 8);
        }
    }
    mem.finalize();
    mem_ = std::move(mem);
    relocated_ = true;
}

void* Linker::symbolAddress(const std::string& name) const {
    int idx = findSymbol(name);
    if (idx < 0 || !relocated_) return nullptr;
    const LinkSymbol& s = syms_[idx];
    if (s.sec == SecKind::Undef) return nullptr;
    return mem_.ptr() + sectionBase(s.sec) + s.offset;
}

} // namespace mtcc

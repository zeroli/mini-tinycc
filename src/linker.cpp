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

    ExecMemory mem(text.size());
    std::memcpy(mem.ptr(), text.data(), text.size());
    uint8_t* base = mem.ptr();
    for (const Reloc& r : relocs_) {
        uint8_t* p = base + r.offset;
        uint64_t s = reinterpret_cast<uint64_t>(base + syms_[r.sym].offset);
        uint64_t v = s + static_cast<uint64_t>(r.addend);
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
    if (s.sec == SecKind::Text) return mem_.ptr() + s.offset;
    return nullptr;
}

} // namespace mtcc

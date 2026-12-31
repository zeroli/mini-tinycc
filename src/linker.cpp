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

void Linker::relocate() {
    if (relocated_) return;
    mem_ = ExecMemory(text.size());
    std::memcpy(mem_.ptr(), text.data(), text.size());
    mem_.finalize();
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

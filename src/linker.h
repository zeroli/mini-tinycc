// linker.h —— 迷你链接器：符号、段与 tcc -run 风格的内存加载
//
// tcc 的 tccelf.c 维护 ELF 风格的符号表（symtab_section）与段；
// tccrun.c 的 tcc_relocate() 把段装入内存并完成重定位。
// 本步只实现最基本的部分：text 段 + 符号定义 + 把代码拷进可执行内存。
#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "jit_memory.h"
#include "section.h"

namespace mtcc {

enum class SecKind { Undef, Text };

struct LinkSymbol {
    std::string name;
    SecKind sec = SecKind::Undef; // Undef 表示只声明未定义
    size_t offset = 0;            // 在所属段中的偏移
};

class Linker {
public:
    Linker();

    Section text{".text"};

    // 查找符号，不存在则创建一个“未定义”符号，返回编号
    int addSymbol(const std::string& name);
    int findSymbol(const std::string& name) const;
    void defineSymbol(int idx, SecKind sec, size_t offset);
    const LinkSymbol& symbol(int idx) const { return syms_[idx]; }

    // 把各段装入可执行内存（tcc_relocate）
    void relocate();
    bool relocated() const { return relocated_; }
    // 取得已装入内存的符号地址（tcc_get_symbol），找不到返回 nullptr
    void* symbolAddress(const std::string& name) const;

private:
    std::vector<LinkSymbol> syms_;
    std::unordered_map<std::string, int> index_;
    ExecMemory mem_;
    bool relocated_ = false;
};

} // namespace mtcc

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

// 重定位类型（对应 ELF 的 R_X86_64_PC32 / R_X86_64_64）
enum class RelType {
    PC32,  // 写入 32 位相对地址：S + A - P
    Abs64, // 写入 64 位绝对地址：S + A
};

struct LinkSymbol {
    std::string name;
    SecKind sec = SecKind::Undef; // Undef 表示只声明未定义
    size_t offset = 0;            // 在所属段中的偏移
};

// 一条重定位记录：“在 sec 段的 offset 处，填入符号 sym 的地址（按 type 计算）”
struct Reloc {
    SecKind sec = SecKind::Text;
    size_t offset = 0;
    int sym = -1;
    RelType type = RelType::PC32;
    int64_t addend = 0;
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

    // 记录一条重定位（tcc 的 put_elf_reloc / greloca）
    void addReloc(SecKind sec, size_t offset, int sym, RelType type, int64_t addend);
    const std::vector<Reloc>& relocs() const { return relocs_; }
    // 丢弃第 n 条之后的重定位（配合代码回滚使用）
    void truncateRelocs(size_t n) { relocs_.resize(n); }

    // 把各段装入可执行内存并完成重定位（tcc_relocate）
    void relocate();
    bool relocated() const { return relocated_; }
    // 取得已装入内存的符号地址（tcc_get_symbol），找不到返回 nullptr
    void* symbolAddress(const std::string& name) const;

private:
    std::vector<LinkSymbol> syms_;
    std::vector<Reloc> relocs_;
    std::unordered_map<std::string, int> index_;
    ExecMemory mem_;
    bool relocated_ = false;
};

} // namespace mtcc

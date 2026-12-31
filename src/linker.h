// linker.h —— 迷你链接器：符号、段与 tcc -run 风格的内存加载
//
// tcc 的 tccelf.c 维护 ELF 风格的符号表（symtab_section）与段；
// tccrun.c 的 tcc_relocate() 把段装入内存并完成重定位。
// 支持 text/data 两个段、全局/局部符号、宿主进程中的绝对地址符号，以及 PC32/Abs64 两种重定位。
#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "host_symbols.h"
#include "jit_memory.h"
#include "section.h"

namespace mtcc {

// Data：已初始化（以及零初始化）的全局数据。tcc 还单独有 bss 段存放零初始化数据，
// 以节省可执行文件体积；我们直接在内存中运行，没有这个必要，统一放进 data。
// Abs：绝对地址符号（ELF 的 SHN_ABS）—— 宿主进程中的函数/变量，地址在编译器之外已经确定。
enum class SecKind { Undef, Text, Data, Abs };

// 重定位类型（对应 ELF 的 R_X86_64_PC32 / R_X86_64_64）
enum class RelType {
    PC32,  // 写入 32 位相对地址：S + A - P
    Abs64, // 写入 64 位绝对地址：S + A
};

struct LinkSymbol {
    std::string name;
    SecKind sec = SecKind::Undef; // Undef 表示只声明未定义
    size_t offset = 0;            // 在所属段中的偏移
    uint64_t addr = 0;            // sec == Abs 时的绝对地址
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
    Section data{".data"};
    Section& section(SecKind k) { return k == SecKind::Data ? data : text; }

    // 查找符号，不存在则创建一个“未定义”符号，返回编号
    int addSymbol(const std::string& name);
    // 创建一个不参与按名查找的“局部”符号（tcc 中的 STB_LOCAL 符号）：
    // 字符串字面量、static 变量/函数都用它，不同翻译单元中的同名 static 互不冲突
    int addLocalSymbol(const std::string& name);
    int findSymbol(const std::string& name) const;
    void defineSymbol(int idx, SecKind sec, size_t offset);
    // 定义一个绝对地址符号（tcc_add_symbol）：让被编译的程序可以调用/访问宿主中的函数或变量
    void defineAbsolute(const std::string& name, const void* addr);
    // 加载动态库，未定义符号也会在其中查找（tcc_add_library）
    bool addLibrary(const std::string& name) { return host_.addLibrary(name); }
    // 在宿主（已加载的 C 运行库等）中查找符号，找不到返回 nullptr
    void* hostSymbol(const std::string& name) const { return host_.lookup(name); }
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
    size_t sectionBase(SecKind k) const { return k == SecKind::Data ? dataBase_ : 0; }
    uint64_t symbolValue(const LinkSymbol& s) const;
    void resolveUndefined();
    bool isCallSite(const Reloc& r) const;

    std::vector<LinkSymbol> syms_;
    std::vector<Reloc> relocs_;
    std::unordered_map<std::string, int> index_;
    HostLibraries host_;
    ExecMemory mem_;
    size_t dataBase_ = 0; // data 段在装入内存中的偏移（紧跟在 text 之后）
    size_t pltBase_ = 0;  // 跳板区（PLT）在装入内存中的偏移（紧跟在 data 之后）
    bool relocated_ = false;
};

} // namespace mtcc

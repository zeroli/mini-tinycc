// symtab.h —— 符号表
//
// tcc 用 Sym 链表 + 哈希表实现符号表：局部符号压在 local_stack 上，
// 离开作用域时 sym_pop() 弹出到进入作用域前的位置。
// 我们用“作用域栈”实现同样的语义：每个作用域一张哈希表，查找时从内向外。
// C 语言有两个独立的名字空间需要我们关心：
//   1. 普通标识符：变量、函数、typedef 名、枚举常量；
//   2. 标签（tag）：struct/union/enum 后面的名字。
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "diag.h"
#include "types.h"

namespace mtcc {

enum class SymKind {
    Var,       // 变量（局部或全局）
    Func,      // 函数
    Typedef,   // typedef 名字
    EnumConst, // 枚举常量
};

struct Symbol {
    std::string name;
    SymKind kind = SymKind::Var;
    TypePtr type;
    SourceLoc loc;

    bool isGlobal = false; // 全局变量或函数
    int offset = 0;        // 局部变量：相对 rbp 的偏移
    int linkSym = -1;      // 全局变量/函数：在链接器符号表中的编号
    int64_t value = 0;     // 枚举常量的值
    bool defined = false;  // 函数已有函数体 / 全局变量已分配存储
    bool initialized = false; // 全局/静态变量已有初始化值（不允许初始化两次）
};

class SymbolTable {
public:
    SymbolTable();

    void pushScope();
    void popScope();
    // 0 表示文件作用域（全局）
    int depth() const { return static_cast<int>(scopes_.size()) - 1; }

    // 在当前作用域声明一个符号；若当前作用域已有同名符号则返回 nullptr
    Symbol* declare(const Symbol& sym);
    // 由内向外查找
    Symbol* lookup(const std::string& name) const;
    // 只在当前作用域查找
    Symbol* lookupCurrent(const std::string& name) const;
    // 只在全局作用域查找
    Symbol* lookupGlobal(const std::string& name) const;

    void declareTag(const std::string& name, TypePtr type);
    TypePtr lookupTag(const std::string& name) const;
    TypePtr lookupTagCurrent(const std::string& name) const;

private:
    struct Scope {
        std::unordered_map<std::string, std::unique_ptr<Symbol>> syms;
        std::unordered_map<std::string, TypePtr> tags;
    };
    std::vector<Scope> scopes_;
};

} // namespace mtcc

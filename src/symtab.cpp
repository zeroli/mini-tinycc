#include "symtab.h"

namespace mtcc {

SymbolTable::SymbolTable() { scopes_.emplace_back(); }

void SymbolTable::pushScope() { scopes_.emplace_back(); }

void SymbolTable::popScope() {
    if (scopes_.size() > 1) scopes_.pop_back();
}

Symbol* SymbolTable::declare(const Symbol& sym) {
    auto& m = scopes_.back().syms;
    if (m.count(sym.name)) return nullptr;
    auto p = std::make_unique<Symbol>(sym);
    Symbol* raw = p.get();
    m[sym.name] = std::move(p);
    return raw;
}

Symbol* SymbolTable::lookup(const std::string& name) const {
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        auto f = it->syms.find(name);
        if (f != it->syms.end()) return f->second.get();
    }
    return nullptr;
}

Symbol* SymbolTable::lookupCurrent(const std::string& name) const {
    auto& m = scopes_.back().syms;
    auto f = m.find(name);
    return f == m.end() ? nullptr : f->second.get();
}

Symbol* SymbolTable::lookupGlobal(const std::string& name) const {
    auto& m = scopes_.front().syms;
    auto f = m.find(name);
    return f == m.end() ? nullptr : f->second.get();
}

void SymbolTable::declareTag(const std::string& name, TypePtr type) {
    scopes_.back().tags[name] = std::move(type);
}

TypePtr SymbolTable::lookupTag(const std::string& name) const {
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        auto f = it->tags.find(name);
        if (f != it->tags.end()) return f->second;
    }
    return nullptr;
}

TypePtr SymbolTable::lookupTagCurrent(const std::string& name) const {
    auto& m = scopes_.back().tags;
    auto f = m.find(name);
    return f == m.end() ? nullptr : f->second;
}

} // namespace mtcc

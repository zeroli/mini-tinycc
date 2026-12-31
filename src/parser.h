// parser.h —— 语法分析器 + 语义分析（对应 tcc 的 tccgen.c）
//
// 单遍编译：递归下降分析的同时直接调用 CodeGen 生成代码，没有 AST。
// 例如分析 `a + b * 2` 时：
//   unary()  → 压入 a
//   unary()  → 压入 b
//   unary()  → 压入 2
//   genOp(*) → 栈顶两项 b、2 变成 (b*2)
//   genOp(+) → 栈顶两项 a、(b*2) 变成结果
#pragma once

#include <string>

#include "codegen.h"
#include "lexer.h"
#include "symtab.h"

namespace mtcc {

class Parser {
public:
    Parser(TokenSource& src, CodeGen& gen);

    // 分析整个翻译单元（一个 .c 文件）
    void parseTranslationUnit();

private:
    // ---- token 处理 ----
    void next();
    bool accept(TK k);
    void expect(TK k, const char* what);
    [[noreturn]] void error(const std::string& msg);

    // ---- 声明 ----
    bool isTypeName() const;
    TypePtr declSpec();
    void funcDefinition(const TypePtr& retType, const std::string& name);
    void localDeclaration();
    Symbol* declareLocal(const std::string& name, const TypePtr& type, const SourceLoc& loc);

    // ---- 语句 ----
    void block();
    void statement();

    // ---- 表达式（按优先级从低到高）----
    void expr();              // 逗号表达式
    void assignExpr();        // 赋值
    void binaryExpr(int minPrec);
    void unaryExpr();
    void postfixExpr();
    void primaryExpr();

    void pushNumber(const Token& t);
    void pushIdent(const Token& t);
    void incDec(bool prefix, TK op);

    TokenSource& src_;
    Token tok_;
    CodeGen& gen_;
    SymbolTable syms_;
    TypePtr curRetType_; // 当前函数的返回类型
};

} // namespace mtcc

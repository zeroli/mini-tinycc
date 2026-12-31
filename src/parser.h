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
#include <unordered_map>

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
    const Token& peek();
    const Token& peekAt(size_t n); // 向前看第 n+1 个 token
    bool accept(TK k);
    void expect(TK k, const char* what);
    [[noreturn]] void error(const std::string& msg);

    // ---- 声明 ----
    // 存储类说明符
    enum class Storage { None, Static, Extern, Typedef };
    // 初始化的目标：data 段中的偏移（全局/静态变量），或相对 rbp 的偏移（局部变量）
    struct InitDst {
        bool data;
        int64_t off;
    };
    bool isTypeName() const;
    bool isTypeToken(const Token& t) const;
    TypePtr declSpec(Storage* sc = nullptr);
    TypePtr structSpec();
    TypePtr enumSpec();
    bool isTypedefName(const Token& t) const;
    void declareTypedef(const Token& nameTok, const TypePtr& ty);
    void skipQualifiers();
    TypePtr declarator(TypePtr base, Token* nameTok);
    TypePtr arraySuffix(TypePtr base);
    TypePtr typeName();
    int64_t constExpr();
    TypePtr paramList(const TypePtr& retType, std::vector<std::string>* names);
    Symbol* declareFunction(const Token& nameTok, const TypePtr& ft, bool isStatic);
    void funcDefinition(Symbol* fs, const std::vector<std::string>& names);
    void globalVariable(const Token& nameTok, TypePtr ty, Storage sc);
    void defineData(Symbol* s, bool hasInit);
    void localDeclaration();
    Symbol* declareLocal(const std::string& name, const TypePtr& type, const SourceLoc& loc);
    // 初始化器（tcc 的 decl_initializer）
    void initializer(const TypePtr& ty, const InitDst& d);
    void initConst(const TypePtr& ty, const InitDst& d, int64_t v);
    int64_t countArrayInit(const TypePtr& ty);
    std::string stringLiteral();

    // ---- 语句 ----
    void block();
    void statement();
    void ifStatement();
    void whileStatement();
    void doStatement();
    void forStatement();
    void switchStatement();
    void caseLabel(bool isDefault);
    void gotoStatement();
    void labelStatement();
    // 在新的 break/continue 链表上下文中分析循环体
    void loopBody(int* breakChain, int* continueChain);

    // ---- 表达式（按优先级从低到高）----
    void expr();              // 逗号表达式
    void assignExpr();        // 赋值
    void condExpr();          // ?:
    void lorExpr();           // ||
    void landExpr();          // &&
    void binaryExpr(int minPrec);
    void unaryExpr();
    void postfixExpr();
    void primaryExpr();

    void pushNumber(const Token& t);
    void pushIdent(const Token& t);
    void callExpr();
    void sizeofExpr();
    void incDec(bool prefix, TK op);

    TokenSource& src_;
    Token tok_;
    std::vector<Token> ahead_; // 向前看缓冲区
    CodeGen& gen_;
    SymbolTable syms_;
    TypePtr curRetType_; // 当前函数的返回类型
    // 当前最内层循环的 break / continue 跳转链（tcc 中作为 block() 的参数 bsym/csym 传递）
    int* breakChain_ = nullptr;
    int* continueChain_ = nullptr;

    // 当前最内层的 switch（case/default 把自己登记到这里）
    struct SwitchCtx {
        TypePtr type;                          // 控制表达式（提升后）的类型
        std::vector<CodeGen::CaseLabel> cases;
        bool hasDefault = false;
        size_t defaultAddr = 0;
    };
    SwitchCtx* switch_ = nullptr;

    // 当前函数中的标签（goto 的目标）。标签的作用域是整个函数。
    struct LabelInfo {
        bool defined = false;
        size_t addr = 0; // 已定义：标签的地址
        int chain = 0;   // 未定义：所有向前跳到它的 goto 组成的跳转链
        SourceLoc loc;   // 第一次出现的位置（报“未定义的标签”用）
    };
    std::unordered_map<std::string, LabelInfo> labels_;
};

} // namespace mtcc

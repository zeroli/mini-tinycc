#include "parser.h"

namespace mtcc {

Parser::Parser(TokenSource& src, CodeGen& gen) : src_(src), gen_(gen) { next(); }

// ---------------------------------------------------------------------------
// token 处理
// ---------------------------------------------------------------------------

void Parser::next() {
    if (!ahead_.empty()) {
        tok_ = ahead_.front();
        ahead_.erase(ahead_.begin());
    } else {
        tok_ = src_.next();
    }
    gen_.loc = tok_.loc;
}

// 向前看一个 token 而不消耗它（区分 (类型)x 与 (表达式) 时需要）
const Token& Parser::peek() { return peekAt(0); }

const Token& Parser::peekAt(size_t n) {
    while (ahead_.size() <= n) {
        if (!ahead_.empty() && ahead_.back().is(TK::Eof)) return ahead_.back();
        ahead_.push_back(src_.next());
    }
    return ahead_[n];
}

bool Parser::accept(TK k) {
    if (tok_.kind != k) return false;
    next();
    return true;
}

void Parser::expect(TK k, const char* what) {
    if (tok_.kind != k)
        error(std::string("此处需要 ") + what + "，但遇到了 '" + (tok_.text.empty() ? tokenKindName(tok_.kind) : tok_.text) + "'");
    next();
}

void Parser::error(const std::string& msg) { errorAt(tok_.loc, msg); }

// ---------------------------------------------------------------------------
// 声明
// ---------------------------------------------------------------------------

bool Parser::isTypeName() const { return isTypeToken(tok_); }

bool Parser::isTypeToken(const Token& t) const {
    switch (t.kind) {
    case TK::KwVoid: case TK::KwChar: case TK::KwShort: case TK::KwInt:
    case TK::KwLong: case TK::KwSigned: case TK::KwUnsigned:
    case TK::KwStatic: case TK::KwExtern: case TK::KwConst: case TK::KwVolatile:
    case TK::KwStruct: case TK::KwUnion: case TK::KwEnum: case TK::KwTypedef:
        return true;
    case TK::Ident:
        // C 语法是“上下文相关”的：标识符是不是类型名，要查符号表才知道。
        // 例如 T * x; 当 T 是 typedef 名时是声明，否则是乘法表达式。
        return isTypedefName(t);
    default:
        return false;
    }
}

bool Parser::isTypedefName(const Token& t) const {
    if (!t.is(TK::Ident)) return false;
    Symbol* s = syms_.lookup(t.text);
    return s && s->kind == SymKind::Typedef;
}

// 声明说明符（tcc 的 parse_btype）。C 允许关键字以任意顺序组合：
//   unsigned long int、long unsigned、short、signed char、long long……
// 先统计每个关键字出现的次数，最后再确定类型。
// 存储类（static/extern）由 sc 带回；不允许出现存储类的地方（类型名、参数）传 nullptr。
// const/volatile 只做语法上的接受：本项目不检查“修改 const 对象”这类错误。
TypePtr Parser::declSpec(Storage* sc) {
    int nVoid = 0, nChar = 0, nShort = 0, nInt = 0, nLong = 0, nSigned = 0, nUnsigned = 0, nStruct = 0;
    TypePtr structTy;
    SourceLoc start = tok_.loc;
    for (;;) {
        if (accept(TK::KwVoid)) ++nVoid;
        else if (accept(TK::KwChar)) ++nChar;
        else if (accept(TK::KwShort)) ++nShort;
        else if (accept(TK::KwInt)) ++nInt;
        else if (accept(TK::KwLong)) ++nLong;
        else if (accept(TK::KwSigned)) ++nSigned;
        else if (accept(TK::KwUnsigned)) ++nUnsigned;
        else if (tok_.is(TK::KwStruct) || tok_.is(TK::KwUnion)) {
            ++nStruct;
            structTy = structSpec();
        }
        else if (tok_.is(TK::KwEnum)) {
            ++nStruct;
            structTy = enumSpec();
        }
        else if (nVoid + nChar + nShort + nInt + nLong + nSigned + nUnsigned + nStruct == 0 && isTypedefName(tok_)) {
            // typedef 名只在还没有其他类型说明符时才当作类型：
            // typedef int T; { long T; } 中的 T 是变量名
            ++nStruct;
            structTy = syms_.lookup(tok_.text)->type;
            next();
        }
        else if (accept(TK::KwConst) || accept(TK::KwVolatile)) continue;
        else if (tok_.is(TK::KwStatic) || tok_.is(TK::KwExtern) || tok_.is(TK::KwTypedef)) {
            if (!sc) error("此处不能使用存储类说明符");
            if (*sc != Storage::None) error("存储类说明符重复");
            *sc = tok_.is(TK::KwStatic) ? Storage::Static : tok_.is(TK::KwExtern) ? Storage::Extern : Storage::Typedef;
            next();
        } else break;
    }
    int total = nVoid + nChar + nShort + nInt + nLong + nSigned + nUnsigned + nStruct;
    if (total == 0) error("此处需要类型名");
    auto bad = [&]() { errorAt(start, "无效的类型说明符组合"); };
    if (nStruct) {
        if (total != 1) bad();
        return structTy;
    }
    if (nSigned && nUnsigned) bad();
    if (nSigned > 1 || nUnsigned > 1 || nInt > 1 || nShort > 1 || nChar > 1 || nVoid > 1 || nLong > 2) bad();
    bool uns = nUnsigned > 0;
    if (nVoid) {
        if (total != 1) bad();
        return tyVoid();
    }
    if (nChar) {
        if (nShort || nInt || nLong) bad();
        return uns ? tyUChar() : tyChar(); // 普通 char 在 x86 上是有符号的
    }
    if (nShort) {
        if (nLong) bad();
        return uns ? tyUShort() : tyShort();
    }
    // long 与 long long 在 LP64/我们的实现中都是 64 位
    if (nLong) return uns ? tyULong() : tyLong();
    return uns ? tyUInt() : tyInt();
}

// 类型是否“完整”（大小已知，可以定义该类型的变量）
static bool isComplete(const TypePtr& t) {
    if (t->isVoid()) return false;
    if (t->isStructOrUnion()) return t->complete;
    if (t->isArray()) return t->arrayLen >= 0 && isComplete(t->base);
    return true;
}

// struct/union 说明符（tcc 的 struct_decl）：
//   struct S { 成员... }   定义（若当前作用域已有不完整的 S，就地补全它）
//   struct S               引用：沿作用域由内向外查找标签，找不到就声明一个不完整类型
//   struct { ... }         匿名结构体
// 不完整类型可以被指针引用：struct Node { struct Node *next; } —— 解析成员时 Node 尚不完整，
// 但指向它的指针大小是已知的；定义结束后同一个 Type 对象被补全，所有指针随之“看到”成员。
TypePtr Parser::structSpec() {
    bool isUnion = tok_.is(TK::KwUnion);
    TypeKind kind = isUnion ? TypeKind::Union : TypeKind::Struct;
    const char* kw = isUnion ? "union" : "struct";
    next();
    std::string tag;
    SourceLoc tagLoc = tok_.loc;
    if (tok_.is(TK::Ident)) {
        tag = tok_.text;
        next();
    }
    auto checkKind = [&](const TypePtr& t) {
        if (t->kind != kind) errorAt(tagLoc, "'" + tag + "' 被声明为不同种类的标签");
    };
    if (!tok_.is(TK::LBrace)) {
        if (tag.empty()) error(std::string("匿名 ") + kw + " 必须带有成员定义");
        TypePtr t = syms_.lookupTag(tag);
        if (t) {
            checkKind(t);
            return t;
        }
        t = newStructType(isUnion, tag);
        syms_.declareTag(tag, t);
        return t;
    }
    TypePtr t;
    if (!tag.empty()) {
        t = syms_.lookupTagCurrent(tag);
        if (t) {
            checkKind(t);
            if (t->complete) errorAt(tagLoc, std::string(kw) + " '" + tag + "' 重复定义");
        }
    }
    if (!t) {
        t = newStructType(isUnion, tag);
        if (!tag.empty()) syms_.declareTag(tag, t);
    }
    next(); // '{'
    std::vector<Member> members;
    while (!accept(TK::RBrace)) {
        if (tok_.is(TK::Eof)) error(std::string(kw) + " 定义没有结束，缺少 '}'");
        TypePtr base = declSpec();
        for (;;) {
            Token nameTok;
            TypePtr mt = declarator(base, &nameTok);
            if (!isComplete(mt)) errorAt(nameTok.loc, "成员 '" + nameTok.text + "' 的类型不完整");
            for (const Member& m : members)
                if (m.name == nameTok.text) errorAt(nameTok.loc, "成员 '" + nameTok.text + "' 重复");
            members.push_back(Member{nameTok.text, mt, 0});
            if (!accept(TK::Comma)) break;
        }
        expect(TK::Semi, "';'");
    }
    layoutStruct(*t, std::move(members));
    return t;
}

// enum 说明符（tcc 的 enum 分支，同样在 struct_decl 里）：
//   enum Color { RED, GREEN = 5, BLUE }   定义：RED=0, GREEN=5, BLUE=6
//   enum Color c;                         引用：必须已经定义过
// 枚举类型的表示与 int 完全相同（4 字节有符号）；枚举常量是普通标识符名字空间里的
// 编译期常量（SymKind::EnumConst），在表达式里直接变成立即数。
TypePtr Parser::enumSpec() {
    next(); // enum
    std::string tag;
    SourceLoc tagLoc = tok_.loc;
    if (tok_.is(TK::Ident)) {
        tag = tok_.text;
        next();
    }
    if (!tok_.is(TK::LBrace)) {
        if (tag.empty()) error("匿名 enum 必须带有枚举常量列表");
        TypePtr t = syms_.lookupTag(tag);
        if (!t) errorAt(tagLoc, "enum '" + tag + "' 未定义");
        if (!t->isEnum) errorAt(tagLoc, "'" + tag + "' 被声明为不同种类的标签");
        return t;
    }
    if (!tag.empty() && syms_.lookupTagCurrent(tag)) {
        TypePtr old = syms_.lookupTagCurrent(tag);
        if (!old->isEnum) errorAt(tagLoc, "'" + tag + "' 被声明为不同种类的标签");
        errorAt(tagLoc, "enum '" + tag + "' 重复定义");
    }
    auto t = std::make_shared<Type>(*tyInt());
    t->isEnum = true;
    t->tag = tag;
    if (!tag.empty()) syms_.declareTag(tag, t);
    next(); // '{'
    int64_t val = 0;
    while (!tok_.is(TK::RBrace)) {
        if (!tok_.is(TK::Ident)) error("此处需要枚举常量名");
        Token nameTok = tok_;
        next();
        if (accept(TK::Assign)) val = constExpr();
        if (val < INT32_MIN || val > INT32_MAX) errorAt(nameTok.loc, "枚举常量 '" + nameTok.text + "' 的值超出 int 范围");
        Symbol s;
        s.name = nameTok.text;
        s.kind = SymKind::EnumConst;
        s.type = tyInt();
        s.loc = nameTok.loc;
        s.value = val;
        if (!syms_.declare(s)) errorAt(nameTok.loc, "'" + nameTok.text + "' 重复定义");
        ++val; // 下一个枚举常量默认是前一个 + 1
        if (!accept(TK::Comma)) break; // 允许最后一个逗号：enum { A, B, }
    }
    expect(TK::RBrace, "'}'");
    return t;
}

// typedef 声明：typedef int T, *PT, A[3];
// typedef 名和变量处在同一个名字空间，只是 kind 不同。同一作用域内用相同类型重复 typedef 是允许的（C11）。
void Parser::declareTypedef(const Token& nameTok, const TypePtr& ty) {
    if (Symbol* old = syms_.lookupCurrent(nameTok.text)) {
        if (old->kind == SymKind::Typedef && sameType(old->type, ty)) return;
        errorAt(nameTok.loc, "'" + nameTok.text + "' 重复定义");
    }
    Symbol s;
    s.name = nameTok.text;
    s.kind = SymKind::Typedef;
    s.type = ty;
    s.loc = nameTok.loc;
    syms_.declare(s);
}

Symbol* Parser::declareLocal(const std::string& name, const TypePtr& type, const SourceLoc& loc) {
    if (type->isVoid()) errorAt(loc, "变量 '" + name + "' 不能是 void 类型");
    if (type->isArray() && type->arrayLen < 0) errorAt(loc, "数组 '" + name + "' 的长度未知");
    if (!isComplete(type)) errorAt(loc, "变量 '" + name + "' 的类型 '" + typeToString(type) + "' 不完整");
    Symbol s;
    s.name = name;
    s.kind = SymKind::Var;
    s.type = type;
    s.loc = loc;
    s.offset = gen_.allocLocal(type->size, type->align);
    Symbol* p = syms_.declare(s);
    if (!p) errorAt(loc, "变量 '" + name + "' 重复定义");
    return p;
}

void Parser::skipQualifiers() {
    while (accept(TK::KwConst) || accept(TK::KwVolatile)) {
    }
}

// 声明符（tcc 的 type_decl）：在基本类型之上叠加 '*' 与 '[N]'。
//   int *p        → 指向 int 的指针
//   int a[2][3]   → 2 个元素的数组，每个元素是 int[3]
//   int *a[4]     → 4 个 int* 组成的数组
// nameTok 为空表示“抽象声明符”（类型名中没有变量名，如 sizeof(int*)）。
// 本项目不支持带括号的声明符（如函数指针 int (*f)(int)）。
TypePtr Parser::declarator(TypePtr base, Token* nameTok) {
    while (accept(TK::Star)) {
        base = pointerTo(base);
        skipQualifiers(); // char *const p
    }
    if (nameTok) {
        if (!tok_.is(TK::Ident)) error("此处需要标识符");
        *nameTok = tok_;
        next();
    }
    return arraySuffix(base);
}

// 数组后缀从左到右书写，但类型要从右向左构造：int a[2][3] 是“2 个 int[3]”
TypePtr Parser::arraySuffix(TypePtr base) {
    if (!accept(TK::LBracket)) return base;
    int len = -1;
    if (!tok_.is(TK::RBracket)) {
        int64_t n = constExpr();
        if (n < 0) error("数组长度不能为负数");
        len = static_cast<int>(n);
    }
    expect(TK::RBracket, "']'");
    TypePtr elem = arraySuffix(base);
    if (elem->isVoid()) error("不能声明 void 数组");
    if (elem->isArray() && elem->arrayLen < 0) error("多维数组只有第一维可以省略长度");
    if (elem->isStructOrUnion() && !elem->complete) error("数组元素的类型 '" + typeToString(elem) + "' 不完整");
    return arrayOf(elem, len);
}

// 类型名：sizeof(int *)、(char)x 等处使用
TypePtr Parser::typeName() {
    TypePtr base = declSpec();
    return declarator(base, nullptr);
}

// 常量表达式（数组长度、case 标签、枚举值……）
int64_t Parser::constExpr() {
    // 常量表达式必须在编译期求值：即使测试时关闭了常量折叠，这里也要强制打开
    bool savedFold = gen_.foldConstants;
    gen_.foldConstants = true;
    condExpr();
    gen_.foldConstants = savedFold;
    if (!gen_.vtopIsConst()) error("此处需要整数常量表达式");
    int64_t v = gen_.vtop().c;
    gen_.vpop();
    return v;
}

// 局部变量声明：int a, *p, arr[10], b = 1, c[] = {1, 2};
// 也支持 static（存储在 data 段，只初始化一次）与 extern（引用全局变量）。
void Parser::localDeclaration() {
    Storage sc = Storage::None;
    TypePtr base = declSpec(&sc);
    if (accept(TK::Semi)) return;
    for (;;) {
        Token nameTok;
        TypePtr ty = declarator(base, &nameTok);
        if (sc == Storage::Typedef) {
            if (tok_.is(TK::Assign)) errorAt(nameTok.loc, "typedef '" + nameTok.text + "' 不能带初始化值");
            declareTypedef(nameTok, ty);
        } else if (sc != Storage::None) {
            // static 局部变量：生命周期是整个程序，只是名字的作用域在块内。
            // 链接器层面它就是一个局部（不导出）的全局变量。
            if (ty->isVoid()) errorAt(nameTok.loc, "变量 '" + nameTok.text + "' 不能是 void 类型");
            Symbol ns;
            ns.name = nameTok.text;
            ns.kind = SymKind::Var;
            ns.type = ty;
            ns.loc = nameTok.loc;
            ns.isGlobal = true;
            Linker& lk = gen_.linker();
            ns.linkSym = sc == Storage::Static ? lk.addLocalSymbol(nameTok.text) : lk.addSymbol(nameTok.text);
            Symbol* p = syms_.declare(ns);
            if (!p) errorAt(nameTok.loc, "变量 '" + nameTok.text + "' 重复定义");
            bool hasInit = accept(TK::Assign);
            if (sc == Storage::Extern) {
                if (hasInit) errorAt(nameTok.loc, "块内的 extern 声明不能带初始化值");
            } else {
                defineData(p, hasInit);
            }
        } else {
            bool hasInit = accept(TK::Assign);
            if (hasInit && ty->isArray() && ty->arrayLen < 0) ty = arrayOf(ty->base, static_cast<int>(countArrayInit(ty)));
            Symbol* sym = declareLocal(nameTok.text, ty, nameTok.loc);
            if (hasInit) {
                // 数组/结构体先整体清零，再写入给出的元素（未给出的元素保持为 0）
                if (ty->isArray() || (ty->isStructOrUnion() && tok_.is(TK::LBrace)))
                    gen_.genZeroLocal(sym->offset, ty->size);
                initializer(sym->type, InitDst{false, sym->offset});
            }
        }
        if (!accept(TK::Comma)) break;
    }
    expect(TK::Semi, "';'");
}

// ---------------------------------------------------------------------------
// 初始化器
// ---------------------------------------------------------------------------

// 相邻的字符串字面量在编译期拼接："ab" "cd" 等价于 "abcd"
std::string Parser::stringLiteral() {
    std::string s;
    while (tok_.is(TK::String)) {
        s += tok_.sval;
        next();
    }
    return s;
}

// 长度未写出的数组 int a[] = {...} / char s[] = "..."：需要先知道元素个数才能分配存储。
// tcc 在这里会先“试分析”一遍初始化器；我们利用向前看缓冲区数一数顶层的元素个数，
// 不消耗任何 token。
int64_t Parser::countArrayInit(const TypePtr& ty) {
    const TypePtr& et = ty->base;
    if (et->isInteger() && et->size == 1 && tok_.is(TK::String)) {
        int64_t n = static_cast<int64_t>(tok_.sval.size());
        for (size_t i = 0; peekAt(i).is(TK::String); ++i) n += static_cast<int64_t>(peekAt(i).sval.size());
        return n + 1; // 结尾的 '\0'
    }
    if (!tok_.is(TK::LBrace)) error("数组的初始化值需要用 '{' 括起来");
    int depth = 1;
    int64_t n = 0;
    bool expectElem = true;
    for (size_t i = 0;; ++i) {
        TK k = peekAt(i).kind;
        if (k == TK::Eof) error("初始化列表没有结束，缺少 '}'");
        if (depth == 1 && expectElem && k != TK::RBrace) {
            ++n;
            expectElem = false;
        }
        if (k == TK::LBrace || k == TK::LParen || k == TK::LBracket) {
            ++depth;
        } else if (k == TK::RBrace || k == TK::RParen || k == TK::RBracket) {
            if (--depth == 0) break;
        } else if (k == TK::Comma && depth == 1) {
            expectElem = true;
        }
    }
    return n;
}

// 把常量 v 作为类型 ty 的值写到初始化目标处
void Parser::initConst(const TypePtr& ty, const InitDst& d, int64_t v) {
    if (d.data) {
        gen_.linker().data.writeBytes(static_cast<size_t>(d.off), &v, static_cast<size_t>(ty->size));
    } else {
        gen_.vpushLocal(ty, static_cast<int>(d.off));
        gen_.vpushi(v, tyInt());
        gen_.vstore();
        gen_.vpop();
    }
}

// 初始化器（tcc 的 decl_initializer）。数组递归处理每个元素，标量计算一个表达式。
//   局部变量：每个标量元素就是一次普通的赋值（生成 mov 指令）；
//   全局/静态变量：值必须在编译期确定，直接写进 data 段的字节里 ——
//   如果值是“符号地址 + 常量”（如 &x、arr + 2、"abc"），就在 data 段记一条 Abs64 重定位，
//   由链接器在装入时填写真实地址。
void Parser::initializer(const TypePtr& ty, const InitDst& d) {
    if (ty->isArray()) {
        const TypePtr& et = ty->base;
        int64_t len = ty->arrayLen;
        if (et->isInteger() && et->size == 1 && tok_.is(TK::String)) {
            std::string s = stringLiteral();
            // C 允许恰好放下所有字符而没有 '\0' 的情况：char s[3] = "abc";
            if (static_cast<int64_t>(s.size()) > len) error("字符串初始化值太长");
            for (size_t i = 0; i < s.size(); ++i) initConst(et, InitDst{d.data, d.off + static_cast<int64_t>(i)}, s[i]);
            return;
        }
        expect(TK::LBrace, "'{'");
        int64_t i = 0;
        while (!tok_.is(TK::RBrace)) {
            if (i >= len) error("初始化值太多");
            initializer(et, InitDst{d.data, d.off + i * et->size});
            ++i;
            if (!accept(TK::Comma)) break;
        }
        expect(TK::RBrace, "'}'");
        return;
    }
    if (ty->isStructOrUnion()) {
        if (!tok_.is(TK::LBrace)) {
            // 用另一个结构体初始化：struct P q = p;（就是一次结构体赋值）
            if (d.data) error("全局/静态结构体只能用 {...} 初始化");
            gen_.vpushLocal(ty, static_cast<int>(d.off));
            assignExpr();
            gen_.vstore();
            gen_.vpop();
            return;
        }
        next();
        // 按成员顺序初始化；联合体只初始化第一个成员
        size_t n = ty->kind == TypeKind::Union ? 1 : ty->members.size();
        size_t i = 0;
        while (!tok_.is(TK::RBrace)) {
            if (i >= n) error("初始化值太多");
            const Member& m = ty->members[i];
            initializer(m.type, InitDst{d.data, d.off + m.offset});
            ++i;
            if (!accept(TK::Comma)) break;
        }
        expect(TK::RBrace, "'}'");
        return;
    }
    if (accept(TK::LBrace)) { // 标量也可以加花括号：int x = {1};
        initializer(ty, d);
        accept(TK::Comma);
        expect(TK::RBrace, "'}'");
        return;
    }
    if (!d.data) {
        gen_.vpushLocal(ty, static_cast<int>(d.off));
        assignExpr();
        gen_.vstore();
        gen_.vpop();
        return;
    }
    bool savedFold = gen_.foldConstants;
    gen_.foldConstants = true;
    assignExpr();
    gen_.genCast(ty);
    gen_.foldConstants = savedFold;
    SValue v = gen_.vtop();
    if (v.kind != VKind::Const || v.lval) error("全局/静态变量的初始化值必须是常量表达式");
    gen_.vpop();
    if (v.sym >= 0) {
        if (ty->size != 8) error("地址常量只能初始化指针或 long 类型的变量");
        gen_.linker().addReloc(SecKind::Data, static_cast<size_t>(d.off), v.sym, RelType::Abs64, v.c);
    } else {
        initConst(ty, d, v.c);
    }
}

// 为全局/静态变量分配 data 段存储并处理初始化值（'=' 已被吃掉时 hasInit 为真）
void Parser::defineData(Symbol* s, bool hasInit) {
    Linker& lk = gen_.linker();
    if (hasInit && s->initialized) error("变量 '" + s->name + "' 重复初始化");
    if (hasInit && s->type->isArray() && s->type->arrayLen < 0) s->type = arrayOf(s->type->base, static_cast<int>(countArrayInit(s->type)));
    if (s->type->isArray() && s->type->arrayLen < 0) error("数组 '" + s->name + "' 的长度未知");
    if (!isComplete(s->type)) error("变量 '" + s->name + "' 的类型 '" + typeToString(s->type) + "' 不完整");
    if (!s->defined) {
        // 链接器符号是多个翻译单元共享的：已被别的翻译单元定义过就是重复定义
        if (lk.symbol(s->linkSym).sec != SecKind::Undef) error("变量 '" + s->name + "' 重复定义");
        size_t off = lk.data.allocate(static_cast<size_t>(s->type->size), static_cast<size_t>(s->type->align));
        lk.defineSymbol(s->linkSym, SecKind::Data, off);
        s->defined = true;
    }
    if (hasInit) {
        s->initialized = true;
        initializer(s->type, InitDst{true, static_cast<int64_t>(lk.symbol(s->linkSym).offset)});
    }
}

// 文件作用域的变量声明。
//   int x;          暂定定义（tentative definition）：分配并清零
//   int x = 1;      定义并初始化（之前的暂定定义会被“补上”初始值）
//   extern int x;   只是声明，存储由别处（可能是另一个翻译单元）定义
//   static int x;   内部链接：其他翻译单元看不到
void Parser::globalVariable(const Token& nameTok, TypePtr ty, Storage sc) {
    if (ty->isVoid()) errorAt(nameTok.loc, "变量 '" + nameTok.text + "' 不能是 void 类型");
    Symbol* s = syms_.lookupGlobal(nameTok.text);
    if (s) {
        if (s->kind != SymKind::Var) errorAt(nameTok.loc, "'" + nameTok.text + "' 重复声明为不同种类的符号");
        if (!sameType(s->type, ty)) {
            // 唯一允许的差别：数组长度从“未知”变为已知（extern int a[]; int a[3];）
            bool completes = s->type->isArray() && ty->isArray() && sameType(s->type->base, ty->base) &&
                             (s->type->arrayLen < 0 || ty->arrayLen < 0);
            if (!completes) errorAt(nameTok.loc, "变量 '" + nameTok.text + "' 的声明与之前的声明冲突");
            if (ty->arrayLen >= 0) s->type = ty;
        }
    } else {
        Symbol ns;
        ns.name = nameTok.text;
        ns.kind = SymKind::Var;
        ns.type = ty;
        ns.loc = nameTok.loc;
        ns.isGlobal = true;
        Linker& lk = gen_.linker();
        ns.linkSym = sc == Storage::Static ? lk.addLocalSymbol(nameTok.text) : lk.addSymbol(nameTok.text);
        s = syms_.declare(ns);
    }
    bool hasInit = accept(TK::Assign);
    if (sc == Storage::Extern && !hasInit) return;
    defineData(s, hasInit);
}

// 翻译单元 = 一串外部声明（tcc 的 decl(VT_CONST)）：
//   声明说明符 声明符 [, 声明符 ...] ;     —— 变量或函数原型
//   声明说明符 声明符 { ... }              —— 函数定义
void Parser::parseTranslationUnit() {
    while (!tok_.is(TK::Eof)) {
        if (accept(TK::Semi)) continue;
        Storage sc = Storage::None;
        TypePtr base = declSpec(&sc);
        if (accept(TK::Semi)) continue;
        for (bool first = true;; first = false) {
            TypePtr ty = base;
            while (accept(TK::Star)) { // 返回指针的函数：int *f(...)，或指针变量
                ty = pointerTo(ty);
                skipQualifiers();
            }
            if (!tok_.is(TK::Ident)) error("此处需要标识符");
            Token nameTok = tok_;
            next();
            if (accept(TK::LParen)) {
                if (sc == Storage::Typedef) errorAt(nameTok.loc, "暂不支持函数类型的 typedef");
                std::vector<std::string> names;
                TypePtr ft = paramList(ty, &names);
                Symbol* fs = declareFunction(nameTok, ft, sc == Storage::Static);
                if (first && tok_.is(TK::LBrace)) {
                    if (fs->defined) errorAt(nameTok.loc, "函数 '" + nameTok.text + "' 重复定义");
                    // 定义时以定义处的参数名为准（原型中的参数名可以不同或省略）
                    fs->type = ft;
                    funcDefinition(fs, names);
                    break;
                }
            } else if (sc == Storage::Typedef) {
                if (tok_.is(TK::Assign)) errorAt(nameTok.loc, "typedef '" + nameTok.text + "' 不能带初始化值");
                declareTypedef(nameTok, arraySuffix(ty));
            } else {
                globalVariable(nameTok, arraySuffix(ty), sc);
            }
            if (accept(TK::Comma)) continue;
            expect(TK::Semi, "';'");
            break;
        }
    }
}

// 参数列表（已吃掉 '('）：( )、(void)、(int a, int b)、(int fmt, ...)
// 返回函数类型，参数名放入 names（未命名参数为空串）
TypePtr Parser::paramList(const TypePtr& retType, std::vector<std::string>* names) {
    if (retType->isStructOrUnion()) error("暂不支持返回结构体的函数（请改用指针）");
    std::vector<Param> params;
    bool variadic = false;
    if (accept(TK::RParen)) return funcType(retType, {}, false, false); // int f()：参数未知
    for (;;) {
        if (accept(TK::Ellipsis)) {
            if (params.empty()) error("'...' 之前至少需要一个具名参数");
            variadic = true;
            break;
        }
        SourceLoc ploc = tok_.loc;
        TypePtr pt = declSpec();
        while (accept(TK::Star)) {
            pt = pointerTo(pt);
            skipQualifiers();
        }
        std::string pname;
        if (tok_.is(TK::Ident)) {
            pname = tok_.text;
            next();
        }
        pt = arraySuffix(pt);
        // 数组形参实际上是指针：int f(int a[]) 等价于 int f(int *a)
        if (pt->isArray()) pt = pointerTo(pt->base);
        if (pt->isStructOrUnion()) errorAt(ploc, "暂不支持按值传递结构体参数（请改用指针）");
        if (pt->isVoid()) {
            // (void) 表示没有参数
            if (params.empty() && pname.empty() && tok_.is(TK::RParen)) break;
            errorAt(ploc, "参数不能是 void 类型");
        }
        params.push_back(Param{pname, pt});
        names->push_back(pname);
        if (!accept(TK::Comma)) break;
    }
    expect(TK::RParen, "')'");
    return funcType(retType, std::move(params), variadic, true);
}

// 在全局作用域登记函数：第一次出现时同时在链接器中创建符号；
// 再次出现（原型 + 定义）时检查前后类型一致。
Symbol* Parser::declareFunction(const Token& nameTok, const TypePtr& ft, bool isStatic) {
    Symbol* s = syms_.lookupGlobal(nameTok.text);
    if (s) {
        if (s->kind != SymKind::Func) errorAt(nameTok.loc, "'" + nameTok.text + "' 重复声明为不同种类的符号");
        bool compatible = sameType(s->type, ft) || !s->type->hasProto || !ft->hasProto;
        if (!compatible || !sameType(s->type->base, ft->base))
            errorAt(nameTok.loc, "函数 '" + nameTok.text + "' 的声明与之前的声明冲突");
        if (!s->type->hasProto) s->type = ft;
        return s;
    }
    Symbol ns;
    ns.name = nameTok.text;
    ns.kind = SymKind::Func;
    ns.type = ft;
    ns.loc = nameTok.loc;
    ns.isGlobal = true;
    ns.linkSym = isStatic ? gen_.linker().addLocalSymbol(nameTok.text) : gen_.linker().addSymbol(nameTok.text);
    return syms_.declare(ns);
}

void Parser::funcDefinition(Symbol* fs, const std::vector<std::string>& names) {
    Linker& lk = gen_.linker();
    // 同一个 Compiler 可以多次 compileString（多个翻译单元），链接器符号是共享的
    if (lk.symbol(fs->linkSym).sec != SecKind::Undef) error("函数 '" + fs->name + "' 重复定义");
    lk.defineSymbol(fs->linkSym, SecKind::Text, gen_.as().pos());
    fs->defined = true;

    const TypePtr& ft = fs->type;
    curRetType_ = ft->base;
    std::vector<int> offs = gen_.genProlog(static_cast<int>(ft->params.size()));
    syms_.pushScope(); // 参数作用域
    for (size_t i = 0; i < ft->params.size(); ++i) {
        if (names[i].empty()) error("函数定义中的参数必须有名字");
        Symbol p;
        p.name = names[i];
        p.kind = SymKind::Var;
        p.type = ft->params[i].type;
        p.loc = tok_.loc;
        p.offset = offs[i];
        if (!syms_.declare(p)) error("参数 '" + names[i] + "' 重复");
    }
    labels_.clear();
    block();
    syms_.popScope();
    for (const auto& kv : labels_)
        if (!kv.second.defined) errorAt(kv.second.loc, "标签 '" + kv.first + "' 未定义");
    gen_.genEpilog();
}

// ---------------------------------------------------------------------------
// 语句
// ---------------------------------------------------------------------------

void Parser::block() {
    expect(TK::LBrace, "'{'");
    syms_.pushScope(); // 每个代码块是一个新的作用域
    while (!tok_.is(TK::RBrace)) {
        if (tok_.is(TK::Eof)) error("代码块没有结束，缺少 '}'");
        if (isTypeName() && !peek().is(TK::Colon)) localDeclaration(); // 'T:' 是标签而非声明
        else statement();
    }
    syms_.popScope();
    next();
}

void Parser::statement() {
    if (tok_.is(TK::LBrace)) {
        block();
    } else if (accept(TK::KwIf)) {
        ifStatement();
    } else if (accept(TK::KwWhile)) {
        whileStatement();
    } else if (accept(TK::KwDo)) {
        doStatement();
    } else if (accept(TK::KwFor)) {
        forStatement();
    } else if (accept(TK::KwSwitch)) {
        switchStatement();
    } else if (accept(TK::KwCase)) {
        caseLabel(false);
    } else if (accept(TK::KwDefault)) {
        caseLabel(true);
    } else if (accept(TK::KwGoto)) {
        gotoStatement();
    } else if (tok_.is(TK::Ident) && peek().is(TK::Colon)) {
        labelStatement();
    } else if (tok_.is(TK::KwBreak)) {
        if (!breakChain_) error("break 不在循环或 switch 中");
        next();
        *breakChain_ = gen_.gjmp(*breakChain_);
        expect(TK::Semi, "';'");
    } else if (tok_.is(TK::KwContinue)) {
        if (!continueChain_) error("continue 不在循环中");
        next();
        *continueChain_ = gen_.gjmp(*continueChain_);
        expect(TK::Semi, "';'");
    } else if (accept(TK::KwReturn)) {
        if (accept(TK::Semi)) {
            if (!curRetType_->isVoid()) error("非 void 函数的 return 语句必须带返回值");
            gen_.genReturn(false);
            return;
        }
        expr();
        if (curRetType_->isVoid()) error("void 函数不能返回值");
        gen_.genCast(curRetType_);
        gen_.genReturn(true);
        expect(TK::Semi, "';'");
    } else if (accept(TK::Semi)) {
        // 空语句
    } else {
        expr();
        gen_.vpop(); // 表达式语句的值被丢弃
        expect(TK::Semi, "';'");
    }
}

// if (c) A else B:
//       <c>  jcc(假) → L1        (genTest 返回的链表 t)
//       <A>  jmp → L2            (链表 u)
//   L1: <B>
//   L2:
void Parser::ifStatement() {
    expect(TK::LParen, "'('");
    expr();
    expect(TK::RParen, "')'");
    int t = gen_.genTest(true, 0);
    statement();
    if (accept(TK::KwElse)) {
        int u = gen_.gjmp(0);
        gen_.gsym(t);
        statement();
        gen_.gsym(u);
    } else {
        gen_.gsym(t);
    }
}

void Parser::loopBody(int* breakChain, int* continueChain) {
    int* savedB = breakChain_;
    int* savedC = continueChain_;
    breakChain_ = breakChain;
    continueChain_ = continueChain;
    statement();
    breakChain_ = savedB;
    continueChain_ = savedC;
}

// while (c) S:
//   D:  <c>  jcc(假) → 出口      （break 也挂到这条“出口”链表上）
//       <S>  jmp D               （continue 的目标也是 D）
//   出口:
void Parser::whileStatement() {
    size_t d = gen_.ind();
    expect(TK::LParen, "'('");
    expr();
    expect(TK::RParen, "')'");
    int a = gen_.genTest(true, 0);
    int b = 0;
    loopBody(&a, &b);
    gen_.gjmpAddr(d);
    gen_.gsym(a);
    gen_.gsymAddr(b, d);
}

// do S while (c);
//   D:  <S>
//   C:  <c>  jcc(真) → D         （continue 的目标是 C）
//   出口:
void Parser::doStatement() {
    size_t d = gen_.ind();
    int a = 0, b = 0;
    loopBody(&a, &b);
    if (!accept(TK::KwWhile)) error("do 语句缺少 while");
    gen_.gsym(b);
    expect(TK::LParen, "'('");
    expr();
    expect(TK::RParen, "')'");
    int c = gen_.genTest(false, 0);
    gen_.gsymAddr(c, d);
    gen_.gsym(a);
    expect(TK::Semi, "';'");
}

// for (init; cond; inc) S:
//        <init>
//   D:   <cond> jcc(假) → 出口
//        jmp → BODY
//   C:   <inc>  jmp D             （continue 的目标是 C）
//   BODY:<S>    jmp C
//   出口:
// 单遍编译器无法“先看 inc 再生成”，所以要用跳转把 inc 绕过去 —— 这正是 tcc 的做法。
void Parser::forStatement() {
    expect(TK::LParen, "'('");
    syms_.pushScope(); // for (int i = 0; ...) 中的 i 只在循环内可见
    if (isTypeName()) {
        localDeclaration(); // 已经吃掉了 ';'
    } else {
        if (!tok_.is(TK::Semi)) {
            expr();
            gen_.vpop();
        }
        expect(TK::Semi, "';'");
    }
    size_t d = gen_.ind();
    size_t c = d;
    int a = 0, b = 0;
    if (!tok_.is(TK::Semi)) {
        expr();
        a = gen_.genTest(true, 0);
    }
    expect(TK::Semi, "';'");
    if (!tok_.is(TK::RParen)) {
        int e = gen_.gjmp(0);
        c = gen_.ind();
        expr();
        gen_.vpop();
        gen_.gjmpAddr(d);
        gen_.gsym(e);
    }
    expect(TK::RParen, "')'");
    loopBody(&a, &b);
    gen_.gjmpAddr(c);
    gen_.gsym(a);
    gen_.gsymAddr(b, c);
    syms_.popScope();
}

// switch (e) S（tcc 的 block() 中 TOK_SWITCH 分支）。
// 单遍编译器的难点：分派代码需要知道所有 case 的值和地址，而它们要等 S 解析完才知道。
// 办法是先跳过 S，把分派代码放在 S 之后：
//        <e>  存入临时槽 slot
//        jmp DISPATCH
//   S:   ...case 1: ...  case 2: ...  default: ...   （case 只记录“值 → 当前地址”）
//        jmp 出口                                    （S 正常结束时不能掉进分派代码）
//   DISPATCH:
//        cmp [slot], 1 ; je case1 ...   jmp default 或 出口
//   出口:                                             （break 也跳到这里）
void Parser::switchStatement() {
    expect(TK::LParen, "'('");
    expr();
    expect(TK::RParen, "')'");
    if (!gen_.vtop().type->isInteger()) error("switch 的控制表达式必须是整数类型");
    TypePtr t = integerPromote(gen_.vtop().type);
    gen_.genCast(t);
    int slot = gen_.allocLocal(8, 8);
    gen_.vstoreSlot(slot);
    int dispatch = gen_.gjmp(0);

    SwitchCtx ctx;
    ctx.type = t;
    SwitchCtx* savedSwitch = switch_;
    int* savedBreak = breakChain_;
    int brk = 0;
    switch_ = &ctx;
    breakChain_ = &brk; // continue 不变：switch 里的 continue 属于外层循环
    statement();
    switch_ = savedSwitch;
    breakChain_ = savedBreak;

    brk = gen_.gjmp(brk);
    gen_.gsym(dispatch);
    gen_.vpushLocal(t, slot);
    int noMatch = gen_.genSwitch(ctx.cases);
    if (ctx.hasDefault) gen_.gsymAddr(noMatch, ctx.defaultAddr);
    else gen_.gsym(noMatch);
    gen_.gsym(brk);
}

// case 常量: / default:   —— 只是把“当前代码地址”登记到最内层 switch，然后继续解析后面的语句
void Parser::caseLabel(bool isDefault) {
    SourceLoc loc = tok_.loc;
    if (!switch_) errorAt(loc, isDefault ? "default 不在 switch 中" : "case 不在 switch 中");
    if (isDefault) {
        if (switch_->hasDefault) errorAt(loc, "switch 中有多个 default");
        switch_->hasDefault = true;
        switch_->defaultAddr = gen_.ind();
    } else {
        int64_t v = constExpr();
        // case 值要先转换成（提升后的）控制表达式类型再比较
        if (switch_->type->size == 4) v = switch_->type->isUnsigned ? int64_t(uint32_t(v)) : int64_t(int32_t(v));
        for (const CodeGen::CaseLabel& c : switch_->cases)
            if (c.value == v) errorAt(loc, "case 值 " + std::to_string(v) + " 重复");
        switch_->cases.push_back(CodeGen::CaseLabel{v, gen_.ind()});
    }
    expect(TK::Colon, "':'");
    statement();
}

// goto L;   标签的作用域是整个函数，所以可以向前跳（L 尚未出现）也可以向后跳。
// 向前跳时和 break 一样，把跳转挂到该标签的链表上，等标签出现时回填。
void Parser::gotoStatement() {
    if (!tok_.is(TK::Ident)) error("goto 后面需要标签名");
    auto it = labels_.find(tok_.text);
    if (it == labels_.end()) {
        LabelInfo li;
        li.loc = tok_.loc;
        it = labels_.emplace(tok_.text, li).first;
    }
    LabelInfo& L = it->second;
    if (L.defined) gen_.gjmpAddr(L.addr);
    else L.chain = gen_.gjmp(L.chain);
    next();
    expect(TK::Semi, "';'");
}

// 标签:  语句
void Parser::labelStatement() {
    Token nameTok = tok_;
    next(); // 标识符
    next(); // ':'
    LabelInfo& L = labels_[nameTok.text];
    if (L.defined) errorAt(nameTok.loc, "标签 '" + nameTok.text + "' 重复定义");
    L.defined = true;
    L.loc = nameTok.loc;
    L.addr = gen_.ind();
    gen_.gsym(L.chain); // 回填之前所有向前的 goto
    L.chain = 0;
    statement();
}

// ---------------------------------------------------------------------------
// 表达式
// ---------------------------------------------------------------------------

void Parser::expr() {
    assignExpr();
    while (accept(TK::Comma)) {
        gen_.vpop();
        assignExpr();
    }
}

static bool isAssignOp(TK k, TK* binop) {
    switch (k) {
    case TK::AddAssign: *binop = TK::Plus; return true;
    case TK::SubAssign: *binop = TK::Minus; return true;
    case TK::MulAssign: *binop = TK::Star; return true;
    case TK::DivAssign: *binop = TK::Slash; return true;
    case TK::ModAssign: *binop = TK::Percent; return true;
    case TK::ShlAssign: *binop = TK::Shl; return true;
    case TK::ShrAssign: *binop = TK::Shr; return true;
    case TK::AndAssign: *binop = TK::Amp; return true;
    case TK::OrAssign: *binop = TK::Or; return true;
    case TK::XorAssign: *binop = TK::Xor; return true;
    default: return false;
    }
}

// 赋值是右结合的：a = b = c 等价于 a = (b = c)
void Parser::assignExpr() {
    condExpr();
    TK binop;
    if (tok_.is(TK::Assign)) {
        if (!gen_.vtop().lval) error("赋值号左边不是左值");
        next();
        assignExpr();
        gen_.vstore();
    } else if (isAssignOp(tok_.kind, &binop)) {
        // a += b 编译为：复制左值 a，计算 a + b，再存回 a（tcc 中也是 vdup + gen_op + vstore）
        if (!gen_.vtop().lval) error("复合赋值号左边不是左值");
        next();
        gen_.vdup();
        assignExpr();
        gen_.genOp(binop);
        gen_.vstore();
    }
}

// c ? a : b
// 两个分支的值都存入同一个 8 字节栈槽，汇合后以“公共类型”的左值读出。
// 因为寄存器中的值总是按自身类型规范化过的 64 位数，再按（不窄于它的）公共类型
// 从内存读出低位，就正好完成了类型转换。
void Parser::condExpr() {
    lorExpr();
    if (!accept(TK::Question)) return;
    // 两个分支中可能各自发生寄存器溢出，汇合时值栈状态必须一致，所以先全部溢出
    gen_.saveRegs(1);
    int t = gen_.genTest(true, 0);
    int slot = gen_.allocLocal(8, 8);

    expr();
    gen_.decay();
    TypePtr t1 = gen_.vtop().type;
    if (t1->isVoid()) gen_.vpop();
    else gen_.vstoreSlot(slot);
    int u = gen_.gjmp(0);
    gen_.gsym(t);

    expect(TK::Colon, "':'");
    condExpr();
    gen_.decay();
    TypePtr t2 = gen_.vtop().type;
    if (t2->isVoid()) gen_.vpop();
    else gen_.vstoreSlot(slot);
    gen_.gsym(u);

    if (t1->isVoid() || t2->isVoid()) {
        gen_.vpushi(0, tyVoid());
        return;
    }
    TypePtr rt;
    if (t1->isInteger() && t2->isInteger()) rt = usualArithConv(t1, t2);
    else rt = t1->isPtr() ? t1 : t2;
    gen_.vpushLocal(rt, slot);
}

// a || b || c：任何一个为真就跳到“真”出口；全部为假则顺序执行下来。
// 结果是一个 Jmp 值（跳转来的为 1，顺序执行为 0），完全不需要 setcc。
void Parser::lorExpr() {
    landExpr();
    if (!tok_.is(TK::OrOr)) return;
    gen_.saveRegs(1);
    int t = 0;
    for (;;) {
        t = gen_.genTest(false, t);
        if (!accept(TK::OrOr)) break;
        landExpr();
    }
    gen_.vpushJmp(VKind::Jmp, t);
}

// a && b && c：任何一个为假就跳到“假”出口（JmpI：跳转来的为 0）
void Parser::landExpr() {
    binaryExpr(1);
    if (!tok_.is(TK::AndAnd)) return;
    gen_.saveRegs(1);
    int t = 0;
    for (;;) {
        t = gen_.genTest(true, t);
        if (!accept(TK::AndAnd)) break;
        binaryExpr(1);
    }
    gen_.vpushJmp(VKind::JmpI, t);
}
static int binaryPrec(TK k) {
    switch (k) {
    case TK::Or: return 1;
    case TK::Xor: return 2;
    case TK::Amp: return 3;
    case TK::Eq: case TK::Ne: return 4;
    case TK::Lt: case TK::Le: case TK::Gt: case TK::Ge: return 5;
    case TK::Shl: case TK::Shr: return 6;
    case TK::Plus: case TK::Minus: return 7;
    case TK::Star: case TK::Slash: case TK::Percent: return 8;
    default: return 0;
    }
}

// 优先级爬升法：tcc 为每一级优先级写一个函数（expr_or、expr_xor…），效果相同
void Parser::binaryExpr(int minPrec) {
    unaryExpr();
    for (;;) {
        int p = binaryPrec(tok_.kind);
        if (p == 0 || p < minPrec) break;
        TK op = tok_.kind;
        next();
        binaryExpr(p + 1); // 左结合：右操作数只吸收更高优先级的运算符
        gen_.genOp(op);
    }
}

void Parser::unaryExpr() {
    if (tok_.is(TK::LParen) && isTypeToken(peek())) {
        // 类型转换 (类型名) 表达式
        next();
        TypePtr ty = typeName();
        expect(TK::RParen, "')'");
        unaryExpr();
        if (ty->isArray() || ty->isFunc()) error("不能转换为数组或函数类型");
        if (ty->isVoid()) { // (void)x：丢弃值
            gen_.vpop();
            gen_.vpushi(0, tyVoid());
            return;
        }
        gen_.genCast(ty);
        // 转换的结果不是左值：(int)x = 1 是非法的
        if (gen_.vtop().lval) gen_.gv();
        return;
    }
    if (accept(TK::Plus)) {
        unaryExpr();
        gen_.genCast(integerPromote(gen_.vtop().type));
    } else if (accept(TK::Minus)) {
        // -x 实现为 0 - x：直接复用 genOp，常量还会被自动折叠
        gen_.vpushi(0, tyInt());
        unaryExpr();
        gen_.genOp(TK::Minus);
    } else if (accept(TK::Tilde)) {
        unaryExpr(); // ~x 实现为 x ^ -1
        gen_.vpushi(-1, tyInt());
        gen_.genOp(TK::Xor);
    } else if (accept(TK::Not)) {
        unaryExpr();
        gen_.genLogicalNot();
    } else if (accept(TK::Amp)) {
        unaryExpr();
        // 数组名本身不是左值（它的“值”就是地址），&arr 得到指向整个数组的指针，地址不变
        if (gen_.vtop().type->isArray() && !gen_.vtop().lval) gen_.vtop().type = pointerTo(gen_.vtop().type);
        else gen_.genAddrOf();
    } else if (accept(TK::Star)) {
        unaryExpr();
        gen_.genDeref();
    } else if (accept(TK::KwSizeof)) {
        sizeofExpr();
    } else if (tok_.is(TK::Inc) || tok_.is(TK::Dec)) {
        TK op = tok_.kind == TK::Inc ? TK::Plus : TK::Minus;
        next();
        unaryExpr();
        incDec(true, op);
    } else {
        postfixExpr();
    }
}

// sizeof(类型名) 或 sizeof 表达式。结果类型为 unsigned long（size_t）。
// 对表达式只需要它的类型：先拍快照，照常分析（可能生成代码），取得类型后整体回滚。
// 所以 sizeof(i++) 不会真的让 i 自增 —— 和 C 标准要求的一样。
void Parser::sizeofExpr() {
    TypePtr ty;
    if (tok_.is(TK::LParen)) {
        next();
        if (isTypeName()) {
            ty = typeName();
            expect(TK::RParen, "')'");
        } else {
            CodeGen::Snapshot snap = gen_.snapshot();
            gen_.allowCode();
            expr();
            expect(TK::RParen, "')'");
            ty = gen_.vtop().type;
            gen_.restore(snap);
        }
    } else {
        CodeGen::Snapshot snap = gen_.snapshot();
        gen_.allowCode();
        unaryExpr();
        ty = gen_.vtop().type;
        gen_.restore(snap);
    }
    if (ty->isVoid() || ty->isFunc()) error("不能对 '" + typeToString(ty) + "' 求 sizeof");
    if (ty->isArray() && ty->arrayLen < 0) error("不能对长度未知的数组求 sizeof");
    if (ty->isStructOrUnion() && !ty->complete) error("不能对不完整类型 '" + typeToString(ty) + "' 求 sizeof");
    gen_.vpushi(ty->size, tyULong());
}

// ++x / --x / x++ / x--
void Parser::incDec(bool prefix, TK op) {
    if (!gen_.vtop().lval) error("++/-- 的操作数必须是左值");
    if (prefix) {
        // ++x 就是 x += 1：结果是新值
        gen_.vdup();
        gen_.vpushi(1, tyInt());
        gen_.genOp(op);
        gen_.vstore();
    } else {
        // x++：先把旧值取到寄存器里，再计算并存回新值，最后丢弃新值只保留旧值
        gen_.vdup();         // [x, x]
        gen_.gv();           // [x, 旧值]
        gen_.vswap();        // [旧值, x]
        gen_.vdup();         // [旧值, x, x]
        gen_.vpushi(1, tyInt());
        gen_.genOp(op);      // [旧值, x, 新值]
        gen_.vstore();       // [旧值, 新值]
        gen_.vpop();         // [旧值]
    }
}

void Parser::postfixExpr() {
    primaryExpr();
    for (;;) {
        if (tok_.is(TK::Inc) || tok_.is(TK::Dec)) {
            TK op = tok_.kind == TK::Inc ? TK::Plus : TK::Minus;
            next();
            incDec(false, op);
        } else if (accept(TK::LParen)) {
            callExpr();
        } else if (accept(TK::LBracket)) {
            // a[i] 就是 *(a + i)：指针算术会自动乘以元素大小
            expr();
            expect(TK::RBracket, "']'");
            gen_.genOp(TK::Plus);
            gen_.genDeref();
        } else if (tok_.is(TK::Dot) || tok_.is(TK::Arrow)) {
            // p->m 就是 (*p).m
            bool arrow = tok_.is(TK::Arrow);
            next();
            if (arrow) {
                gen_.decay();
                const TypePtr& pt = gen_.vtop().type;
                if (!pt->isPtr() || !pt->base->isStructOrUnion())
                    error("'->' 的左边必须是结构体或联合体指针，而不是 '" + typeToString(pt) + "'");
                gen_.genDeref();
            }
            TypePtr st = gen_.vtop().type;
            if (!st->isStructOrUnion()) error("'.' 的左边必须是结构体或联合体，而不是 '" + typeToString(st) + "'");
            if (!st->complete) error("不完整类型 '" + typeToString(st) + "' 没有成员");
            if (!tok_.is(TK::Ident)) error("此处需要成员名");
            const Member* m = st->findMember(tok_.text);
            if (!m) error("'" + typeToString(st) + "' 没有名为 '" + tok_.text + "' 的成员");
            Member mem = *m;
            next();
            gen_.genMember(mem);
        } else {
            break;
        }
    }
    if (gen_.vtop().type->isFunc()) error("函数名只能用于调用（暂不支持函数指针）");
}

// 函数调用 f(a, b)（已吃掉 '('）：依次计算各实参并按形参类型转换，然后 genCall。
// 没有原型的函数与变参部分的实参，按“默认实参提升”处理（char/short → int）。
void Parser::callExpr() {
    TypePtr ft = gen_.vtop().type;
    if (!ft->isFunc()) error("被调用的对象不是函数");
    int n = 0;
    if (!tok_.is(TK::RParen)) {
        for (;;) {
            assignExpr();
            gen_.decay();
            const TypePtr& at = gen_.vtop().type;
            if (at->isVoid()) error("void 值不能作为实参");
            if (ft->hasProto && static_cast<size_t>(n) < ft->params.size())
                gen_.genCast(ft->params[static_cast<size_t>(n)].type);
            else if (at->isInteger())
                gen_.genCast(integerPromote(at));
            ++n;
            if (!accept(TK::Comma)) break;
        }
    }
    expect(TK::RParen, "')'");
    size_t np = ft->params.size();
    if (ft->hasProto && (static_cast<size_t>(n) < np || (static_cast<size_t>(n) > np && !ft->variadic)))
        error("实参个数不对：需要 " + std::to_string(np) + " 个，实际 " + std::to_string(n) + " 个");
    gen_.genCall(n, ft->base);
}

void Parser::pushIdent(const Token& t) {
    Symbol* s = syms_.lookup(t.text);
    if (!s) errorAt(t.loc, "未声明的标识符 '" + t.text + "'");
    if (s->kind == SymKind::Typedef) errorAt(t.loc, "'" + t.text + "' 是类型名，不能用在表达式中");
    if (s->kind == SymKind::EnumConst) {
        gen_.vpushi(s->value, tyInt()); // 枚举常量就是一个 int 立即数
    } else if (s->kind == SymKind::Func) {
        gen_.vpushSym(s->type, s->linkSym);
    } else if (s->isGlobal) {
        gen_.vpushGlobal(s->type, s->linkSym); // 全局/静态变量：通过 RIP 相对寻址访问
    } else {
        gen_.vpushLocal(s->type, s->offset);
        // 数组变量的“值”是它的首地址，不是左值（不能 arr = ...）
        if (s->type->isArray()) gen_.vtop().lval = false;
    }
}

// 整数常量的类型：能放进 int 就是 int，否则依次尝试 unsigned int、long、unsigned long
void Parser::pushNumber(const Token& t) {
    uint64_t v = t.ival;
    bool decimal = t.text.size() < 2 || t.text[0] != '0';
    TypePtr ty;
    if (t.isChar) ty = tyInt();
    else if (!t.isLong && !t.isUnsigned && v <= INT32_MAX) ty = tyInt();
    else if (!t.isLong && (t.isUnsigned || !decimal) && v <= UINT32_MAX) ty = tyUInt();
    else if (!t.isUnsigned && v <= static_cast<uint64_t>(INT64_MAX)) ty = tyLong();
    else ty = tyULong();
    gen_.vpushi(static_cast<int64_t>(v), ty);
}

void Parser::primaryExpr() {
    if (tok_.is(TK::Number)) {
        pushNumber(tok_);
        next();
    } else if (tok_.is(TK::Ident)) {
        pushIdent(tok_);
        next();
    } else if (tok_.is(TK::String)) {
        // 字符串字面量：内容（含结尾 '\0'）放进 data 段，用一个局部符号指向它，
        // 表达式的值就是这个 char 数组（使用时退化为 char*）。tcc 放在只读的 .rodata 段。
        std::string s = stringLiteral();
        Linker& lk = gen_.linker();
        int sym = lk.addLocalSymbol(".L.str");
        size_t off = lk.data.allocate(s.size() + 1, 1);
        lk.data.writeBytes(off, s.data(), s.size());
        lk.defineSymbol(sym, SecKind::Data, off);
        gen_.vpushGlobal(arrayOf(tyChar(), static_cast<int>(s.size() + 1)), sym);
    } else if (accept(TK::LParen)) {
        expr();
        expect(TK::RParen, "')'");
    } else {
        error("此处需要表达式");
    }
}

} // namespace mtcc

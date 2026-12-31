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
const Token& Parser::peek() {
    if (ahead_.empty()) ahead_.push_back(src_.next());
    return ahead_.front();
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
        return true;
    default:
        return false;
    }
}

// 声明说明符（tcc 的 parse_btype）。C 允许关键字以任意顺序组合：
//   unsigned long int、long unsigned、short、signed char、long long……
// 先统计每个关键字出现的次数，最后再确定类型。
TypePtr Parser::declSpec() {
    int nVoid = 0, nChar = 0, nShort = 0, nInt = 0, nLong = 0, nSigned = 0, nUnsigned = 0;
    SourceLoc start = tok_.loc;
    for (;;) {
        if (accept(TK::KwVoid)) ++nVoid;
        else if (accept(TK::KwChar)) ++nChar;
        else if (accept(TK::KwShort)) ++nShort;
        else if (accept(TK::KwInt)) ++nInt;
        else if (accept(TK::KwLong)) ++nLong;
        else if (accept(TK::KwSigned)) ++nSigned;
        else if (accept(TK::KwUnsigned)) ++nUnsigned;
        else break;
    }
    int total = nVoid + nChar + nShort + nInt + nLong + nSigned + nUnsigned;
    if (total == 0) error("此处需要类型名");
    auto bad = [&]() { errorAt(start, "无效的类型说明符组合"); };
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

Symbol* Parser::declareLocal(const std::string& name, const TypePtr& type, const SourceLoc& loc) {
    if (type->isVoid()) errorAt(loc, "变量 '" + name + "' 不能是 void 类型");
    if (type->isArray() && type->arrayLen < 0) errorAt(loc, "数组 '" + name + "' 的长度未知");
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

// 声明符（tcc 的 type_decl）：在基本类型之上叠加 '*' 与 '[N]'。
//   int *p        → 指向 int 的指针
//   int a[2][3]   → 2 个元素的数组，每个元素是 int[3]
//   int *a[4]     → 4 个 int* 组成的数组
// nameTok 为空表示“抽象声明符”（类型名中没有变量名，如 sizeof(int*)）。
// 本项目不支持带括号的声明符（如函数指针 int (*f)(int)）。
TypePtr Parser::declarator(TypePtr base, Token* nameTok) {
    while (accept(TK::Star)) base = pointerTo(base);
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

// 局部变量声明：int a, *p, arr[10], b = 1;
void Parser::localDeclaration() {
    TypePtr base = declSpec();
    for (;;) {
        Token nameTok;
        TypePtr ty = declarator(base, &nameTok);
        Symbol* sym = declareLocal(nameTok.text, ty, nameTok.loc);
        if (accept(TK::Assign)) {
            if (sym->type->isArray()) error("暂不支持数组的初始化");
            // 初始化就是一次普通的赋值：压入变量，计算右值，vstore
            gen_.vpushLocal(sym->type, sym->offset);
            assignExpr();
            gen_.vstore();
            gen_.vpop();
        }
        if (!accept(TK::Comma)) break;
    }
    expect(TK::Semi, "';'");
}

void Parser::parseTranslationUnit() {
    while (!tok_.is(TK::Eof)) {
        TypePtr base = declSpec();
        Token nameTok;
        while (accept(TK::Star)) base = pointerTo(base); // 返回指针的函数：int *f(...)
        if (!tok_.is(TK::Ident)) error("此处需要函数名");
        nameTok = tok_;
        next();
        expect(TK::LParen, "'('");
        std::vector<std::string> names;
        TypePtr ft = paramList(base, &names);
        Symbol* fs = declareFunction(nameTok, ft);
        if (accept(TK::Semi)) continue; // 只是函数原型（声明）
        if (!tok_.is(TK::LBrace)) error("函数声明后需要 ';' 或函数体");
        if (fs->defined) errorAt(nameTok.loc, "函数 '" + nameTok.text + "' 重复定义");
        // 定义时以定义处的参数名为准（原型中的参数名可以不同或省略）
        fs->type = ft;
        funcDefinition(fs, names);
    }
}

// 参数列表（已吃掉 '('）：( )、(void)、(int a, int b)、(int fmt, ...)
// 返回函数类型，参数名放入 names（未命名参数为空串）
TypePtr Parser::paramList(const TypePtr& retType, std::vector<std::string>* names) {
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
        while (accept(TK::Star)) pt = pointerTo(pt);
        std::string pname;
        if (tok_.is(TK::Ident)) {
            pname = tok_.text;
            next();
        }
        pt = arraySuffix(pt);
        // 数组形参实际上是指针：int f(int a[]) 等价于 int f(int *a)
        if (pt->isArray()) pt = pointerTo(pt->base);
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
Symbol* Parser::declareFunction(const Token& nameTok, const TypePtr& ft) {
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
    ns.linkSym = gen_.linker().addSymbol(nameTok.text);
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
    block();
    syms_.popScope();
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
        if (isTypeName()) localDeclaration();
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
    if (s->kind == SymKind::Func) {
        gen_.vpushSym(s->type, s->linkSym);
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
    } else if (accept(TK::LParen)) {
        expr();
        expect(TK::RParen, "')'");
    } else {
        error("此处需要表达式");
    }
}

} // namespace mtcc

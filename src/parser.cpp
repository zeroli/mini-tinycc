#include "parser.h"

namespace mtcc {

Parser::Parser(TokenSource& src, CodeGen& gen) : src_(src), gen_(gen) { next(); }

// ---------------------------------------------------------------------------
// token 处理
// ---------------------------------------------------------------------------

void Parser::next() {
    tok_ = src_.next();
    gen_.loc = tok_.loc;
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

bool Parser::isTypeName() const { return tok_.is(TK::KwInt); }

TypePtr Parser::declSpec() {
    if (accept(TK::KwInt)) return tyInt();
    error("此处需要类型名");
}

Symbol* Parser::declareLocal(const std::string& name, const TypePtr& type, const SourceLoc& loc) {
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

// 局部变量声明：int a, b = 1, c;
void Parser::localDeclaration() {
    TypePtr base = declSpec();
    for (;;) {
        if (!tok_.is(TK::Ident)) error("此处需要变量名");
        Token nameTok = tok_;
        next();
        Symbol* sym = declareLocal(nameTok.text, base, nameTok.loc);
        if (accept(TK::Assign)) {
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
        if (!tok_.is(TK::Ident)) error("此处需要函数名");
        std::string name = tok_.text;
        next();
        expect(TK::LParen, "'('");
        expect(TK::RParen, "')'");
        funcDefinition(base, name);
    }
}

void Parser::funcDefinition(const TypePtr& retType, const std::string& name) {
    Linker& lk = gen_.linker();
    int sym = lk.addSymbol(name);
    if (lk.symbol(sym).sec != SecKind::Undef) error("函数 '" + name + "' 重复定义");
    lk.defineSymbol(sym, SecKind::Text, gen_.as().pos());

    curRetType_ = retType;
    gen_.genProlog();
    block();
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
        expr();
        gen_.genCast(curRetType_);
        gen_.genReturn();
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
    TypePtr t1 = gen_.vtop().type;
    if (t1->isVoid()) gen_.vpop();
    else gen_.vstoreSlot(slot);
    int u = gen_.gjmp(0);
    gen_.gsym(t);

    expect(TK::Colon, "':'");
    condExpr();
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
    } else if (tok_.is(TK::Inc) || tok_.is(TK::Dec)) {
        TK op = tok_.kind == TK::Inc ? TK::Plus : TK::Minus;
        next();
        unaryExpr();
        incDec(true, op);
    } else {
        postfixExpr();
    }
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
        } else {
            break;
        }
    }
}

void Parser::pushIdent(const Token& t) {
    Symbol* s = syms_.lookup(t.text);
    if (!s) errorAt(t.loc, "未声明的标识符 '" + t.text + "'");
    gen_.vpushLocal(s->type, s->offset);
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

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

TypePtr Parser::declSpec() {
    if (accept(TK::KwInt)) return tyInt();
    error("此处需要类型名");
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
    while (!tok_.is(TK::RBrace)) {
        if (tok_.is(TK::Eof)) error("代码块没有结束，缺少 '}'");
        statement();
    }
    next();
}

void Parser::statement() {
    if (tok_.is(TK::LBrace)) {
        block();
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

void Parser::assignExpr() { binaryExpr(1); }

// 二元运算符的优先级（数字越大越优先）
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
        unaryExpr(); // !x 实现为 x == 0
        gen_.vpushi(0, tyInt());
        gen_.genOp(TK::Eq);
    } else {
        primaryExpr();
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
    } else if (accept(TK::LParen)) {
        expr();
        expect(TK::RParen, "')'");
    } else {
        error("此处需要表达式");
    }
}

} // namespace mtcc

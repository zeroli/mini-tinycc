#include "lexer.h"
#include "test_framework.h"

using namespace mtcc;

static std::vector<Token> lex(const std::string& s) {
    return tokenize(makeSourceFromString(s, "t.c"));
}

TEST(Lexer, KeywordsAndIdentifiers) {
    auto t = lex("int main while _x1 sizeof");
    EXPECT_EQ(t.size(), 6u);
    EXPECT_TRUE(t[0].is(TK::KwInt));
    EXPECT_TRUE(t[1].is(TK::Ident));
    EXPECT_EQ(t[1].text, std::string("main"));
    EXPECT_TRUE(t[2].is(TK::KwWhile));
    EXPECT_TRUE(t[3].is(TK::Ident));
    EXPECT_TRUE(t[4].is(TK::KwSizeof));
    EXPECT_TRUE(t[5].is(TK::Eof));
}

TEST(Lexer, Numbers) {
    auto t = lex("0 42 0x1F 017 10u 7L 3ul");
    EXPECT_EQ(t[0].ival, 0u);
    EXPECT_EQ(t[1].ival, 42u);
    EXPECT_EQ(t[2].ival, 31u);
    EXPECT_EQ(t[3].ival, 15u);
    EXPECT_TRUE(t[4].isUnsigned);
    EXPECT_TRUE(t[5].isLong);
    EXPECT_TRUE(t[6].isUnsigned && t[6].isLong);
}

TEST(Lexer, CharConstants) {
    auto t = lex(R"('a' '\n' '\0' '\x41' '\101' '\\')");
    EXPECT_EQ(t[0].ival, 97u);
    EXPECT_TRUE(t[0].isChar);
    EXPECT_EQ(t[1].ival, 10u);
    EXPECT_EQ(t[2].ival, 0u);
    EXPECT_EQ(t[3].ival, 65u);
    EXPECT_EQ(t[4].ival, 65u);
    EXPECT_EQ(t[5].ival, 92u);
}

TEST(Lexer, Strings) {
    auto t = lex(R"("hello\tworld\n" "")");
    EXPECT_TRUE(t[0].is(TK::String));
    EXPECT_EQ(t[0].sval, std::string("hello\tworld\n"));
    EXPECT_EQ(t[1].sval, std::string(""));
}

TEST(Lexer, PunctuatorsLongestMatch) {
    auto t = lex("a>>=b->c...++--<<=!=&&||");
    TK expect[] = {TK::Ident, TK::ShrAssign, TK::Ident, TK::Arrow, TK::Ident, TK::Ellipsis,
                   TK::Inc,   TK::Dec,       TK::ShlAssign, TK::Ne, TK::AndAnd, TK::OrOr, TK::Eof};
    EXPECT_EQ(t.size(), sizeof(expect) / sizeof(expect[0]));
    for (size_t i = 0; i < t.size() && i < sizeof(expect) / sizeof(expect[0]); ++i)
        EXPECT_TRUE(t[i].kind == expect[i]);
}

TEST(Lexer, CommentsAndLocations) {
    auto t = lex("// line comment\n  /* block\n comment */ x\ny");
    EXPECT_EQ(t[0].text, std::string("x"));
    EXPECT_EQ(t[0].loc.line, 3);
    EXPECT_EQ(t[0].loc.col, 13);
    EXPECT_TRUE(t[0].bol);
    EXPECT_TRUE(t[1].bol);
    EXPECT_EQ(t[1].loc.line, 4);
}

TEST(Lexer, BolAndSpaceFlags) {
    auto t = lex("#define A(x) x\n  # y");
    EXPECT_TRUE(t[0].is(TK::Hash) && t[0].bol);
    EXPECT_FALSE(t[1].bol);     // define
    EXPECT_FALSE(t[3].spaceBefore); // ( 紧跟在 A 后面
    EXPECT_TRUE(t[7].is(TK::Hash) && t[7].bol);
}

TEST(Lexer, LineContinuation) {
    auto t = lex("a \\\n b");
    EXPECT_EQ(t.size(), 3u);
    EXPECT_FALSE(t[1].bol);
}

TEST(Lexer, Errors) {
    EXPECT_THROW(lex("\"abc"), CompileError);
    EXPECT_THROW(lex("/* abc"), CompileError);
    EXPECT_THROW(lex("1.5"), CompileError);
    EXPECT_THROW(lex("09"), CompileError);
    EXPECT_THROW(lex("a @ b"), CompileError);
    EXPECT_THROW(lex("''"), CompileError);
}

#include "symtab.h"
#include "test_framework.h"
#include "types.h"

using namespace mtcc;

TEST(Types, BasicSizes) {
    EXPECT_EQ(tyChar()->size, 1);
    EXPECT_EQ(tyShort()->size, 2);
    EXPECT_EQ(tyInt()->size, 4);
    EXPECT_EQ(tyLong()->size, 8);
    EXPECT_EQ(pointerTo(tyChar())->size, 8);
    EXPECT_EQ(arrayOf(tyInt(), 10)->size, 40);
    EXPECT_EQ(arrayOf(arrayOf(tyChar(), 3), 2)->size, 6);
}

TEST(Types, StructLayout) {
    // struct { char c; int i; char d; long l; } —— 典型的填充示例
    auto st = newStructType(false, "S");
    EXPECT_FALSE(st->complete);
    layoutStruct(*st, {{"c", tyChar(), 0}, {"i", tyInt(), 0}, {"d", tyChar(), 0}, {"l", tyLong(), 0}});
    EXPECT_TRUE(st->complete);
    EXPECT_EQ(st->findMember("c")->offset, 0);
    EXPECT_EQ(st->findMember("i")->offset, 4);
    EXPECT_EQ(st->findMember("d")->offset, 8);
    EXPECT_EQ(st->findMember("l")->offset, 16);
    EXPECT_EQ(st->size, 24);
    EXPECT_EQ(st->align, 8);
    EXPECT_TRUE(st->findMember("x") == nullptr);
}

TEST(Types, UnionLayout) {
    auto u = newStructType(true, "U");
    layoutStruct(*u, {{"c", tyChar(), 0}, {"a", arrayOf(tyShort(), 3), 0}, {"i", tyInt(), 0}});
    EXPECT_EQ(u->findMember("i")->offset, 0);
    EXPECT_EQ(u->size, 8); // 最大成员 6 字节，按 4 对齐
}

TEST(Types, ArithConversions) {
    EXPECT_TRUE(usualArithConv(tyChar(), tyChar()) == tyInt());
    EXPECT_TRUE(usualArithConv(tyInt(), tyLong()) == tyLong());
    EXPECT_TRUE(usualArithConv(tyInt(), tyUInt()) == tyUInt());
    EXPECT_TRUE(usualArithConv(tyUInt(), tyLong()) == tyLong());
    EXPECT_TRUE(usualArithConv(tyULong(), tyInt()) == tyULong());
    EXPECT_TRUE(integerPromote(tyUShort()) == tyInt());
}

TEST(Types, ToStringAndSame) {
    EXPECT_EQ(typeToString(pointerTo(tyChar())), std::string("char *"));
    EXPECT_EQ(typeToString(arrayOf(tyUInt(), 4)), std::string("unsigned int [4]"));
    auto f = funcType(tyInt(), {{"a", tyInt()}, {"s", pointerTo(tyChar())}}, true);
    EXPECT_EQ(typeToString(f), std::string("int (int, char *, ...)"));
    EXPECT_TRUE(sameType(pointerTo(tyInt()), pointerTo(tyInt())));
    EXPECT_FALSE(sameType(pointerTo(tyInt()), pointerTo(tyUInt())));
    EXPECT_FALSE(sameType(newStructType(false, "A"), newStructType(false, "A")));
}

TEST(SymTab, ScopesAndShadowing) {
    SymbolTable st;
    Symbol g;
    g.name = "x";
    g.type = tyInt();
    g.isGlobal = true;
    EXPECT_TRUE(st.declare(g) != nullptr);
    EXPECT_TRUE(st.declare(g) == nullptr); // 同一作用域重复声明

    st.pushScope();
    Symbol l = g;
    l.isGlobal = false;
    l.type = tyChar();
    EXPECT_TRUE(st.declare(l) != nullptr); // 内层可以遮蔽外层
    EXPECT_TRUE(st.lookup("x")->type == tyChar());
    EXPECT_TRUE(st.lookupGlobal("x")->type == tyInt());
    EXPECT_EQ(st.depth(), 1);
    st.popScope();

    EXPECT_TRUE(st.lookup("x")->type == tyInt());
    EXPECT_TRUE(st.lookup("y") == nullptr);
}

TEST(SymTab, TagsAreSeparateNamespace) {
    SymbolTable st;
    auto s = newStructType(false, "x");
    st.declareTag("x", s);
    EXPECT_TRUE(st.lookup("x") == nullptr);
    st.pushScope();
    EXPECT_TRUE(st.lookupTag("x") == s);
    EXPECT_TRUE(st.lookupTagCurrent("x") == nullptr);
    st.popScope();
}

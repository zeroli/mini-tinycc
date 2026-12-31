#include "diag.h"
#include "source.h"
#include "test_framework.h"

using namespace mtcc;

TEST(Diag, ErrorMessageContainsLocation) {
    SourceLoc loc{std::make_shared<const std::string>("a.c"), 3, 7};
    try {
        errorAt(loc, "缺少分号");
        EXPECT_TRUE(false);
    } catch (const CompileError& e) {
        EXPECT_EQ(std::string(e.what()), std::string("a.c:3:7: 错误: 缺少分号"));
        EXPECT_EQ(e.message(), std::string("缺少分号"));
        EXPECT_EQ(e.loc().line, 3);
    }
}

TEST(Diag, FatalErrorWithoutLocation) {
    try {
        fatalError("未定义符号 'foo'");
    } catch (const CompileError& e) {
        EXPECT_EQ(std::string(e.what()), std::string("错误: 未定义符号 'foo'"));
    }
}

TEST(Source, LineText) {
    auto f = makeSourceFromString("int a;\r\nint b;\nlast", "t.c");
    EXPECT_EQ(f->lineText(1), std::string("int a;"));
    EXPECT_EQ(f->lineText(2), std::string("int b;"));
    EXPECT_EQ(f->lineText(3), std::string("last"));
    EXPECT_EQ(f->lineText(4), std::string(""));
    EXPECT_EQ(*f->name, std::string("t.c"));
}

TEST(Source, MissingFileThrows) {
    EXPECT_THROW(loadSourceFile("no_such_file_xyz.c"), CompileError);
    EXPECT_FALSE(fileExists("no_such_file_xyz.c"));
}

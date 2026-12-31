#include "test_framework.h"
#include "test_util.h"

#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using mtcc::Compiler;
using mtcc::CompileError;

static long long run2(const std::string& src) {
    long long a = runC(src, true);
    long long b = runC(src, false);
    EXPECT_EQ(a, b);
    return a;
}

static bool hasError(const std::string& src, const std::string& msg) {
    return compileError(src).find(msg) != std::string::npos;
}

TEST(Preprocessor, ObjectMacros) {
    EXPECT_EQ(run2("#define N 10\nint main() { return N * 2; }"), 20);
    // 宏的展开结果会被再次扫描：A → B+1 → 2+1
    EXPECT_EQ(run2("#define A B + 1\n#define B 2\nint main() { return A; }"), 3);
    // 宏不会在自己的展开结果中再次展开（隐藏集）
    EXPECT_EQ(run2("int main() { int x = 5;\n#define x (x + 1)\nreturn x; }"), 6);
    EXPECT_EQ(run2("#define a b\n#define b a\nint main() { int a = 1, b = 2; return a * 10 + b; }"), 12);
    // #undef 之后恢复为普通标识符；空宏
    EXPECT_EQ(run2("#define V 3\nint g = V;\n#undef V\nint V = 4;\n#define EMPTY\nint main() { EMPTY return g * 10 + V; EMPTY }"), 34);
    // 关键字也可以被定义成宏
    EXPECT_EQ(run2("#define const\n#define integer int\ninteger main() { const integer x = 9; return x; }"), 9);
}

TEST(Preprocessor, FunctionMacros) {
    EXPECT_EQ(run2("#define SQ(x) ((x) * (x))\nint main() { return SQ(3 + 1); }"), 16);
    // 括号里的逗号不分隔实参
    EXPECT_EQ(run2("#define FIRST(a, b) a\nint main() { return FIRST((1, 2), 3); }"), 2);
    // 实参先完全展开再代入；嵌套调用
    EXPECT_EQ(run2("#define ADD(a, b) ((a) + (b))\n#define DBL(x) ADD(x, x)\nint main() { return DBL(ADD(1, 2)); }"), 6);
    // 名字后面不是 '(' 就不是宏调用
    EXPECT_EQ(run2("#define F(x) 100\nint main() { int F = 3; return F + F(0); }"), 103);
    // 无参函数宏；实参跨行
    EXPECT_EQ(run2("#define ZERO() 0\n#define MAX(a, b) ((a) > (b) ? (a) : (b))\nint main() { return ZERO() + MAX(\n4,\n7); }"), 7);
    // 宏展开结果中的函数宏名，后面的 '(' 可以来自源文件
    EXPECT_EQ(run2("#define G(x) (x * 2)\n#define H G\nint main() { return H(21); }"), 42);
}

TEST(Preprocessor, StringizeAndPaste) {
    EXPECT_EQ(run2("#define S(x) #x\nint main() { return sizeof(S(a   +   b)); }"), 6); // "a + b"
    EXPECT_EQ(run2("#define S(x) #x\nint main() { char *s = S(\"hi\\n\"); return sizeof(S(\"hi\\n\")) * 100 + s[0]; }"), 700 + '"'); // "\"hi\\n\""
    EXPECT_EQ(run2("#define CAT(a, b) a ## b\nint main() { int xy = 7; return CAT(x, y) + CAT(1, 2); }"), 19);
    // ## 两侧的实参不展开
    EXPECT_EQ(run2("#define N 5\n#define CAT(a, b) a ## b\nint main() { int N1 = 8; return CAT(N, 1); }"), 8);
    // 用 ## 生成函数名
    const char* src = R"(
#define DEFINE_GETTER(name, val) int get_ ## name() { return val; }
DEFINE_GETTER(one, 1)
DEFINE_GETTER(ten, 10)
int main() { return get_one() + get_ten(); }
)";
    EXPECT_EQ(run2(src), 11);
}

TEST(Preprocessor, Variadic) {
    const char* src = R"(
int sum3(int a, int b, int c) { return a + b * 10 + c * 100; }
int one(int a) { return a; }
#define SUM(...) sum3(__VA_ARGS__)
#define CALL(f, ...) f(__VA_ARGS__)
int main() { return SUM(1, 2, 3) + CALL(one, 4000) + CALL(sum3, 0, 0, 0); }
)";
    EXPECT_EQ(run2(src), 4321);
}

TEST(Preprocessor, Conditionals) {
    const char* src = R"(
#define LEVEL 2
int main() {
#if LEVEL == 1
    return 1;
#elif LEVEL == 2
  #ifdef UNDEFINED_THING
    return 20;
  #else
    return 22;
  #endif
#else
    return 3;
#endif
}
)";
    EXPECT_EQ(run2(src), 22);
    EXPECT_EQ(run2("#if defined(FOO) || !defined BAR\nint main() { return 1; }\n#else\nint main() { return 2; }\n#endif"), 1);
    // 未定义的标识符在 #if 中当作 0；各种运算符
    EXPECT_EQ(run2("#if NOT_DEFINED\nint x = 1;\n#elif (1 << 4) + 2 * 3 == 22 && 7 % 4 == 3 && (0 ? 0 : -1) < 0\nint x = 2;\n#endif\nint main() { return x; }"), 2);
    // 被跳过的组里的指令不执行；嵌套的 #if 也被正确跳过
    EXPECT_EQ(run2("#if 0\n#define X 1\n#if 1\n#error 不应该执行\n#endif\n#else\n#define X 5\n#endif\nint main() { return X; }"), 5);
    // 头文件保护的写法
    EXPECT_EQ(run2("#ifndef G\n#define G\nint a = 1;\n#endif\n#ifndef G\nint a = 2;\n#endif\nint main() { return a; }"), 1);
}

TEST(Preprocessor, Builtins) {
    EXPECT_EQ(run2("int main() {\n\nreturn __LINE__;\n}"), 3);
    EXPECT_EQ(run2("#define L __LINE__\nint main() {\nreturn L;\n}"), 3);
    EXPECT_EQ(run2("int main() { return sizeof(__FILE__); }"), 7); // "test.c"
    EXPECT_EQ(run2("#if defined(__MINITCC__) && defined(__x86_64__)\nint main() { return 1; }\n#endif"), 1);
}

TEST(Preprocessor, SystemHeaders) {
    const char* src = R"(
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
struct P { char c; long v; };
int main() {
    char buf[32];
    char *p = malloc(16);
    sprintf(buf, "%d-%s", 42, "ok");
    strcpy(p, buf);
    if (strcmp(p, "42-ok") != 0) return -1;
    free(p);
    if (p == NULL) return -2;
    return toupper('a') == 'A' ? (int)strlen(buf) + offsetof(struct P, v) * 10 : -3;
}
)";
    EXPECT_EQ(run2(src), 85);
}

TEST(Preprocessor, IncludeFiles) {
    fs::path dir = fs::temp_directory_path() / "minitcc_pp_test";
    fs::create_directories(dir / "inc");
    auto write = [](const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; };
    write(dir / "util.h", "#ifndef UTIL_H\n#define UTIL_H\nint twice(int x) { return x * 2; }\n#include \"inner.h\"\n#endif\n");
    write(dir / "inner.h", "#define INNER 100\n");
    write(dir / "once.h", "#pragma once\nint once_val = 3;\n");
    write(dir / "inc" / "lib.h", "#define LIBVAL 7\n");
    write(dir / "main.c",
          "#include \"util.h\"\n#include \"util.h\"\n#include \"once.h\"\n#include \"once.h\"\n#include <lib.h>\n"
          "int main() { return twice(INNER) + once_val + LIBVAL; }\n");
    Compiler c;
    c.addIncludePath((dir / "inc").string());
    c.compileFile((dir / "main.c").string());
    EXPECT_EQ(c.run(), 210);

    // 找不到头文件 / 头文件中的错误报告头文件中的位置
    write(dir / "bad.h", "int f() { return }\n");
    write(dir / "bad.c", "#include \"bad.h\"\n");
    std::string msg, where;
    try {
        Compiler c2;
        c2.compileFile((dir / "bad.c").string());
    } catch (const CompileError& e) {
        msg = e.message();
        where = e.loc().str();
    }
    EXPECT_TRUE(where.find("bad.h:1") != std::string::npos);
    EXPECT_TRUE(hasError("#include \"no_such_header.h\"\n", "找不到头文件 'no_such_header.h'"));
    fs::remove_all(dir);
}

TEST(Preprocessor, CommandLineDefines) {
    Compiler c;
    c.define("N=5");
    c.define("DEBUG");
    c.define("TWICE(x)=((x)*2)");
    c.compileString("int main() {\n#ifdef DEBUG\nreturn TWICE(N) + DEBUG;\n#endif\n}");
    EXPECT_EQ(c.run(), 11);
}

TEST(Preprocessor, PreprocessToString) {
    Compiler c;
    EXPECT_EQ(c.preprocessString("#define X 1 + 2\n#define F(a) [a]\nint y = X * F(X);\nnext line"),
              std::string("int y = 1 + 2 * [1 + 2];\nnext line\n"));
}

TEST(Preprocessor, Errors) {
    EXPECT_TRUE(hasError("#error 自定义的错误\n", "#error 自定义的错误"));
    EXPECT_TRUE(hasError("#if 1\nint x;\n", "没有匹配的 #endif"));
    EXPECT_TRUE(hasError("#else\n", "没有匹配的 #if"));
    EXPECT_TRUE(hasError("#endif\n", "没有匹配的 #if"));
    EXPECT_TRUE(hasError("#if 1\n#else\n#else\n#endif\n", "#else 之后"));
    EXPECT_TRUE(hasError("#define F(a, b) a\nint x = F(1);\n", "需要 2 个参数，实际给了 1 个"));
    EXPECT_TRUE(hasError("#define F(a) a\nint x = F(1;\n", "没有结束"));
    EXPECT_TRUE(hasError("#define F(a) #b\n", "'#' 后面必须是宏参数"));
    EXPECT_TRUE(hasError("#define F(a) ## a\n", "'##' 不能出现在"));
    EXPECT_TRUE(hasError("#define F(a, a) a\n", "重复"));
    EXPECT_TRUE(hasError("#foo\n", "未知的预处理指令 '#foo'"));
    EXPECT_TRUE(hasError("#if 1 / 0\n#endif\n", "除以零"));
    EXPECT_TRUE(hasError("#if\n#endif\n", "缺少表达式"));
    EXPECT_TRUE(hasError("#define CAT(a, b) a ## b\nint x = CAT(+, /);\n", "得不到一个有效的 token"));
}

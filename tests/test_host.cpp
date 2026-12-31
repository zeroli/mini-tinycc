#include "test_framework.h"
#include "test_util.h"

#include <cstring>
#include <string>

using mtcc::Compiler;
using mtcc::CompileError;

static long long run2(const std::string& src) {
    long long a = runC(src, true);
    long long b = runC(src, false);
    EXPECT_EQ(a, b);
    return a;
}

// 被编译程序中常用的 C 库函数原型（还没有预处理器，不能 #include <stdio.h>）
static const char* kDecls = R"(
    int sprintf(char *buf, const char *fmt, ...);
    unsigned long strlen(const char *s);
    int strcmp(const char *a, const char *b);
    void *malloc(unsigned long n);
    void free(void *p);
    void *memset(void *p, int c, unsigned long n);
    void *memcpy(void *d, const void *s, unsigned long n);
    int atoi(const char *s);
)";

TEST(Host, LibcFunctions) {
    std::string d = kDecls;
    EXPECT_EQ(run2(d + "int main() { return strlen(\"hello\") + strcmp(\"abc\", \"abc\"); }"), 5);
    EXPECT_EQ(run2(d + "int main() { return atoi(\"1234\") - 1000; }"), 234);
    const char* mem = R"(
        int main() {
            char *p = malloc(100);
            char *q = malloc(100);
            int i, s = 0;
            memset(p, 7, 100);
            memcpy(q, p, 100);
            for (i = 0; i < 100; i++) s += q[i];
            free(p);
            free(q);
            return s;
        })";
    EXPECT_EQ(run2(d + mem), 700);
}

TEST(Host, VarargsSprintf) {
    std::string d = kDecls;
    const char* src = R"(
        int main() {
            char buf[64];
            int n = sprintf(buf, "%d-%s-%c-%x", 42, "ab", 'z', 255);
            if (strcmp(buf, "42-ab-z-ff") != 0) return -1;
            return n;
        })";
    EXPECT_EQ(run2(d + src), 10);
    // 超过 4 个参数：其余参数通过栈传递
    const char* src2 = R"(
        int main() {
            char buf[64];
            sprintf(buf, "%d %d %d %d %d %d %s", 1, 2, 3, 4, 5, 6, "end");
            return strcmp(buf, "1 2 3 4 5 6 end") == 0;
        })";
    EXPECT_EQ(run2(d + src2), 1);
    // 64 位整数（%lld）与负数；char 实参被提升为 int
    const char* src3 = R"(
        int main() {
            char buf[64];
            char c = -3;
            sprintf(buf, "%lld,%d,%u", 1L << 40, c, 4000000000u);
            return strcmp(buf, "1099511627776,-3,4000000000") == 0;
        })";
    EXPECT_EQ(run2(d + src3), 1);
}

static long long hostAdd6(long long a, long long b, long long c, long long d, long long e, long long f) {
    return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f;
}

static int g_calls = 0;
static void hostRecord(int v) { g_calls += v; }
static unsigned long fakeStrlen(const char*) { return 99; }

TEST(Host, AddSymbol) {
    Compiler c;
    c.addSymbol("add6", reinterpret_cast<void*>(&hostAdd6));
    c.addSymbol("record", reinterpret_cast<void*>(&hostRecord));
    c.compileString(R"(
        long add6(long a, long b, long c, long d, long e, long f);
        void record(int v);
        int main() {
            record(3);
            record(4);
            return add6(1, 2, 3, 4, 5, 6);
        })");
    g_calls = 0;
    EXPECT_EQ(c.run(), 1 + 4 + 9 + 16 + 25 + 36);
    EXPECT_EQ(g_calls, 7);
    // getSymbol 也能取回宿主符号的地址
    EXPECT_TRUE(c.getSymbol("add6") == reinterpret_cast<void*>(&hostAdd6));

    // 用户注册的符号优先于 C 库中的同名函数
    Compiler c2;
    c2.addSymbol("strlen", reinterpret_cast<void*>(&fakeStrlen));
    c2.compileString("unsigned long strlen(const char *s); int main() { return strlen(\"x\"); }");
    EXPECT_EQ(c2.run(), 99);
}

TEST(Host, CallCompiledFromHost) {
    Compiler c;
    c.compileString(R"(
        int sprintf(char *buf, const char *fmt, ...);
        int counter;
        int square(int x) { counter++; return x * x; }
        int fmt(char *buf, int v) { return sprintf(buf, "<%d>", v); }
    )");
    auto square = reinterpret_cast<int (*)(int)>(c.getSymbol("square"));
    auto fmt = reinterpret_cast<int (*)(char*, int)>(c.getSymbol("fmt"));
    int* counter = static_cast<int*>(c.getSymbol("counter"));
    EXPECT_EQ(square(7), 49);
    EXPECT_EQ(square(-3), 9);
    EXPECT_EQ(*counter, 2);
    char buf[32];
    EXPECT_EQ(fmt(buf, 123), 5);
    EXPECT_TRUE(std::strcmp(buf, "<123>") == 0);
}

TEST(Host, Errors) {
    EXPECT_TRUE(compileError("int nosuch_func_xyz(int); int main() { return nosuch_func_xyz(1); }").find("未定义的符号 'nosuch_func_xyz'") != std::string::npos);
    // static 函数不会到宿主中查找
    EXPECT_TRUE(compileError("static int strlen(char *s); int main() { return strlen(\"a\"); }").find("未定义的符号 'strlen'") != std::string::npos);
    // 宿主符号与程序中的定义冲突
    std::string msg;
    try {
        Compiler c;
        c.addSymbol("f", reinterpret_cast<void*>(&hostRecord));
        c.compileString("int f() { return 1; }");
    } catch (const CompileError& e) {
        msg = e.message();
    }
    EXPECT_TRUE(msg.find("重复定义") != std::string::npos);
}

#include "test_framework.h"
#include "test_util.h"

#include <string>

static long long run2(const std::string& src) {
    long long a = runC(src, true);
    long long b = runC(src, false);
    EXPECT_EQ(a, b);
    return a;
}

TEST(IntTypes, Sizes) {
    EXPECT_EQ(run2("int main() { return sizeof(char) + sizeof(short) * 10 + sizeof(int) * 100; }"), 421);
    EXPECT_EQ(run2("int main() { return sizeof(long) + sizeof(long long) * 10 + sizeof(unsigned long int) * 100; }"), 888);
    EXPECT_EQ(run2("int main() { return sizeof(unsigned char) + sizeof(short int) * 10 + sizeof(unsigned) * 100; }"), 421);
    EXPECT_EQ(run2("int main() { char c; short s; long l; return sizeof c + sizeof s * 10 + sizeof l * 100; }"), 821);
}

TEST(IntTypes, CharAndShort) {
    EXPECT_EQ(run2("int main() { char c = 'A'; c += 2; return c; }"), 'C');
    // 截断与符号扩展
    EXPECT_EQ(run2("int main() { char c = 200; return c; }"), -56);
    EXPECT_EQ(run2("int main() { unsigned char c = 200; return c; }"), 200);
    EXPECT_EQ(run2("int main() { unsigned char c = 255; c++; return c; }"), 0);
    EXPECT_EQ(run2("int main() { short s = 40000; return s; }"), 40000 - 65536);
    EXPECT_EQ(run2("int main() { unsigned short s = 65535; s += 2; return s; }"), 1);
    // 字符数组
    const char* src = R"(
        int main() {
            char s[6];
            s[0] = 'h'; s[1] = 'e'; s[2] = 'l'; s[3] = 'l'; s[4] = 'o'; s[5] = 0;
            int n = 0;
            char *p = s;
            while (*p++) n++;
            return n * 1000 + s[1];
        })";
    EXPECT_EQ(run2(src), 5101);
}

TEST(IntTypes, Long) {
    EXPECT_EQ(run2("int main() { long a = 1L << 40; return a >> 38; }"), 4);
    EXPECT_EQ(run2("int main() { long a = 3000000000; long b = a * 3; return b / 1000000000; }"), 9);
    EXPECT_EQ(run2("int main() { int a = 2000000000; long b = (long)a + a; return b == 4000000000; }"), 1);
    // int 溢出会回绕，long 不会
    EXPECT_EQ(run2("int main() { int a = 2000000000; int b = a + a; return b < 0; }"), 1);
    EXPECT_EQ(run2("int main() { long x = -5; return x % 3; }"), -2);
}

TEST(IntTypes, Unsigned) {
    EXPECT_EQ(run2("int main() { unsigned a = 0; a--; return a == 4294967295; }"), 1);
    // 寻常算术转换：-1 被转换为 unsigned，所以 -1 < 0u 为假
    EXPECT_EQ(run2("int main() { return -1 < 0u; }"), 0);
    EXPECT_EQ(run2("int main() { int a = -1; unsigned b = 1; return a < b; }"), 0);
    EXPECT_EQ(run2("int main() { int a = -1; long b = 1; return a < b; }"), 1);
    EXPECT_EQ(run2("int main() { unsigned a = 4294967295; return a / 2 == 2147483647; }"), 1);
    EXPECT_EQ(run2("int main() { unsigned a = 4294967295; return a >> 28; }"), 15);
    EXPECT_EQ(run2("int main() { int a = -16; return a >> 2; }"), -4);
    EXPECT_EQ(run2("int main() { unsigned long a = 0; a = a - 1; return a > 0; }"), 1);
    EXPECT_EQ(run2("int main() { unsigned char a = 250, b = 10; return a + b; }"), 260); // 先提升为 int
}

TEST(IntTypes, Casts) {
    EXPECT_EQ(run2("int main() { return (char)300; }"), 44);
    EXPECT_EQ(run2("int main() { int x = 300; return (unsigned char)x; }"), 44);
    EXPECT_EQ(run2("int main() { int x = -1; return (unsigned short)x; }"), 65535);
    EXPECT_EQ(run2("int main() { long x = 4294967296 + 7; return (int)x; }"), 7);
    EXPECT_EQ(run2("int main() { int x = -1; return (long)(unsigned)x == 4294967295; }"), 1);
    EXPECT_EQ(run2("int main() { int x = -1; return (unsigned long)x == (unsigned long)-1; }"), 1);
    // 指针与整数之间的转换
    EXPECT_EQ(run2("int main() { int a[2]; return (int)((long)(a + 1) - (long)a); }"), 4);
    EXPECT_EQ(run2("int main() { long *a[2]; return (int)((long)(a + 1) - (long)a); }"), 8);
    EXPECT_EQ(run2("int main() { int x = 7; long addr = (long)&x; int *p = (int *)addr; return *p; }"), 7);
    EXPECT_EQ(run2("int main() { int x = 0x01020304; char *p = (char *)&x; return p[0] + p[3] * 10; }"), 14);
    // (void) 丢弃值；(表达式) 与 (类型) 的区分
    EXPECT_EQ(run2("int main() { int x = 3; (void)x; return (x) + 1; }"), 4);
}

TEST(IntTypes, FunctionsWithSmallTypes) {
    const char* src = R"(
        char toUpper(char c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
        unsigned char wrap(unsigned char c) { return c + 1; }
        long big(long a, short b) { return a * b; }
        int main() {
            return (toUpper('q') == 'Q') + (wrap(255) == 0) * 10 + (big(1L << 33, 2) == 1L << 34) * 100;
        })";
    EXPECT_EQ(run2(src), 111);
}

TEST(IntTypes, Errors) {
    EXPECT_TRUE(compileError("int main() { signed unsigned x; return 0; }").find("类型说明符") != std::string::npos);
    EXPECT_TRUE(compileError("int main() { short long x; return 0; }").find("类型说明符") != std::string::npos);
    EXPECT_TRUE(compileError("int main() { int x; (int)x = 1; return 0; }").find("左值") != std::string::npos);
}

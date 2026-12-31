#include "test_framework.h"
#include "test_util.h"

#include <cstring>
#include <string>

static long long run2(const std::string& src) {
    long long a = runC(src, true);
    long long b = runC(src, false);
    EXPECT_EQ(a, b);
    return a;
}

TEST(Globals, ScalarVariables) {
    EXPECT_EQ(run2("int g; int main() { return g; }"), 0); // 未初始化的全局变量为 0
    EXPECT_EQ(run2("int g = 42; int main() { return g; }"), 42);
    EXPECT_EQ(run2("int g; int main() { g = 5; g += 3; g++; return g; }"), 9);
    EXPECT_EQ(run2("char c = -3; short s = 1000; long l = 1L << 40; int main() { return c + s + (l >> 38); }"), 1001);
    EXPECT_EQ(run2("unsigned char uc = 300; int main() { return uc; }"), 44);
    // 全局变量在函数之间共享
    EXPECT_EQ(run2("int cnt; void inc() { cnt++; } int main() { inc(); inc(); inc(); return cnt; }"), 3);
    // 暂定定义 + 后来的初始化；extern 声明
    EXPECT_EQ(run2("int x; int x = 7; extern int x; int main() { return x; }"), 7);
    EXPECT_EQ(run2("extern int y; int main() { return y; } int y = 11;"), 11);
    // 一行声明多个
    EXPECT_EQ(run2("int a = 1, *p, b[3]; int main() { p = &a; b[2] = 4; return *p + b[2]; }"), 5);
}

TEST(Globals, ArraysAndPointers) {
    EXPECT_EQ(run2("int a[5] = {1, 2, 3}; int main() { return a[0] + a[1] + a[2] + a[3] + a[4]; }"), 6);
    EXPECT_EQ(run2("int a[] = {10, 20, 30, 40}; int main() { return sizeof(a) / sizeof(a[0]) + a[3]; }"), 44);
    EXPECT_EQ(run2("int m[2][3] = {{1, 2, 3}, {4, 5, 6}}; int main() { return m[1][2] * 10 + m[0][1]; }"), 62);
    // 地址常量初始化：&x、数组名、&arr[2]，在 data 段中通过 Abs64 重定位填写
    EXPECT_EQ(run2("int x = 5; int *p = &x; int main() { *p = 9; return x; }"), 9);
    EXPECT_EQ(run2("int a[4] = {1, 2, 3, 4}; int *p = &a[2]; int *q = a + 1; int main() { return *p * 10 + *q; }"), 32);
    EXPECT_EQ(run2("int x; int *ps[2] = {&x, &x}; int main() { *ps[1] = 3; return *ps[0]; }"), 3);
    // 全局数组的元素地址相对符号偏移
    EXPECT_EQ(run2("long arr[8]; int main() { long *p = arr; p[7] = 70; return arr[7] + (&arr[7] - arr); }"), 77);
}

TEST(Globals, StringLiterals) {
    EXPECT_EQ(run2("int main() { char *s = \"hello\"; return s[1]; }"), 'e');
    EXPECT_EQ(run2("int main() { return sizeof(\"abc\"); }"), 4);
    EXPECT_EQ(run2("int main() { return \"xyz\"[2]; }"), 'z');
    EXPECT_EQ(run2("int len(char *s) { int n = 0; while (*s++) n++; return n; } int main() { return len(\"hello, world\"); }"), 12);
    // 相邻字符串拼接与转义
    EXPECT_EQ(run2("int main() { char *s = \"ab\" \"cd\"; return s[3] + sizeof(\"ab\" \"cd\"); }"), 'd' + 5);
    EXPECT_EQ(run2("int main() { char *s = \"a\\n\\0b\"; return s[1] * 100 + s[2] + sizeof(\"a\\n\\0b\"); }"), 1005);
    // 全局 char* 与 char 数组
    EXPECT_EQ(run2("char *msg = \"hi\"; int main() { return msg[0] + msg[1]; }"), 'h' + 'i');
    EXPECT_EQ(run2("char buf[] = \"tcc\"; int main() { buf[0] = 'T'; return buf[0] + sizeof(buf); }"), 'T' + 4);
    EXPECT_EQ(run2("char *names[] = {\"zero\", \"one\", \"two\"}; int main() { return names[2][1]; }"), 'w');
}

TEST(Globals, LocalInitializers) {
    EXPECT_EQ(run2("int main() { int a[4] = {1, 2}; return a[0] * 1000 + a[1] * 100 + a[2] * 10 + a[3]; }"), 1200);
    EXPECT_EQ(run2("int main() { int a[] = {5, 6, 7}; return sizeof(a) + a[2]; }"), 19);
    EXPECT_EQ(run2("int main() { int x = 2; int a[3] = {x, x * 2, x * 3}; return a[0] + a[1] + a[2]; }"), 12);
    EXPECT_EQ(run2("int main() { char s[] = \"abc\"; s[0] = 'x'; return s[0] + s[3] + sizeof(s); }"), 'x' + 4);
    EXPECT_EQ(run2("int main() { char s[8] = \"hi\"; return s[1] + s[7]; }"), 'i');
    EXPECT_EQ(run2("int main() { int m[2][2] = {{1, 2}, {3}}; return m[0][1] * 100 + m[1][0] * 10 + m[1][1]; }"), 230);
    EXPECT_EQ(run2("int main() { int x = {7}; return x; }"), 7);
    // 每次进入都重新初始化
    EXPECT_EQ(run2("int f(int k) { int a[3] = {k}; a[1] += k; return a[0] + a[1] + a[2]; } int main() { f(1); return f(4); }"), 8);
}

TEST(Globals, StaticAndExtern) {
    // static 局部变量只初始化一次，值在调用之间保留
    EXPECT_EQ(run2("int next() { static int n = 10; return n++; } int main() { next(); next(); return next(); }"), 12);
    EXPECT_EQ(run2("int f() { static int a[3]; a[0]++; return a[0]; } int main() { f(); f(); return f(); }"), 3);
    // 两个函数中同名的 static 变量互不干扰
    EXPECT_EQ(run2("int f() { static int c; return ++c; } int g() { static int c = 100; return ++c; }"
                   "int main() { f(); f(); return f() + g(); }"),
              104);
    EXPECT_EQ(run2("static int s = 3; static int twice(int x) { return x * 2; } int main() { return twice(s); }"), 6);
    EXPECT_EQ(run2("int g = 8; int main() { extern int g; return g; }"), 8);
    EXPECT_EQ(run2("int main() { static char *s = \"ok\"; return s[0]; }"), 'o');
    // const 只是被接受
    EXPECT_EQ(run2("const int k = 4; int main() { const char *const p = \"ab\"; return k + p[1]; }"), 4 + 'b');
}

TEST(Globals, HostAccess) {
    // 通过 getSymbol 可以从宿主程序读写 JIT 程序的全局变量（libtcc 的 tcc_get_symbol 同样可以）
    mtcc::Compiler c;
    c.compileString("int counter = 5; char name[] = \"mini\"; int bump() { return ++counter; }", "t.c");
    int* counter = static_cast<int*>(c.getSymbol("counter"));
    char* name = static_cast<char*>(c.getSymbol("name"));
    EXPECT_TRUE(counter != nullptr);
    EXPECT_TRUE(name != nullptr);
    EXPECT_EQ(*counter, 5);
    EXPECT_TRUE(std::strcmp(name, "mini") == 0);
    *counter = 100;
    auto bump = reinterpret_cast<int (*)()>(c.getSymbol("bump"));
    EXPECT_EQ(bump(), 101);
    EXPECT_EQ(*counter, 101);
}

TEST(Globals, MultipleUnits) {
    // 多个翻译单元共享同一个链接器：extern 引用另一个单元定义的变量，static 互不可见
    mtcc::Compiler c;
    c.compileString("int shared = 20; static int hidden = 1; int getHidden() { return hidden; }", "a.c");
    c.compileString("extern int shared; static int hidden = 2; int getHidden();"
                    "int main() { return shared + hidden * 10 + getHidden(); }",
                    "b.c");
    EXPECT_EQ(c.run(), 41);
}

TEST(Globals, DocExample) {
    const char* src = R"(
        int counter;
        int table[] = {1, 2, 3, 4};
        int *mid = &table[2];
        char *names[] = {"zero", "one"};
        static int hidden = 7;
        int next(void) { static int n = 10; return n++; }
        int main() {
            char buf[] = "tcc";
            int a[4] = {1, 2};
            return *mid + names[1][0] + next() + buf[0] + a[3] + counter + hidden;
        })";
    EXPECT_EQ(run2(src), 3 + 'o' + 10 + 't' + 0 + 0 + 7);
}

TEST(Globals, Errors) {
    EXPECT_TRUE(compileError("int x = 1; int x = 2; int main() { return 0; }").find("重复") != std::string::npos);
    EXPECT_TRUE(compileError("int y; int z = y; int main() { return 0; }").find("常量") != std::string::npos);
    EXPECT_TRUE(compileError("int y; int z = y + 1; int main() { return 0; }").find("常量") != std::string::npos);
    EXPECT_TRUE(compileError("int x; char x; int main() { return 0; }").find("冲突") != std::string::npos);
    EXPECT_TRUE(compileError("int a[2] = {1, 2, 3}; int main() { return 0; }").find("太多") != std::string::npos);
    EXPECT_TRUE(compileError("char s[2] = \"abc\"; int main() { return 0; }").find("太长") != std::string::npos);
    EXPECT_TRUE(compileError("int x; int *p = &x; int q = &x; int main() { return 0; }").find("常量") != std::string::npos);
    EXPECT_TRUE(compileError("extern int nope; int main() { return nope; }").find("未定义的符号 'nope'") != std::string::npos);
    EXPECT_TRUE(compileError("int main() { int a[3] = 1; return 0; }").find("'{'") != std::string::npos);
    EXPECT_TRUE(compileError("int f() { return 0; } int f; int main() { return 0; }").find("不同种类") != std::string::npos);
}

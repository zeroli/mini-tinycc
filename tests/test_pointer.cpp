#include "test_framework.h"
#include "test_util.h"

#include <string>

static long long run2(const std::string& src) {
    long long a = runC(src, true);
    long long b = runC(src, false);
    EXPECT_EQ(a, b);
    return a;
}

TEST(Pointer, AddrAndDeref) {
    EXPECT_EQ(run2("int main() { int x = 3; int *p = &x; return *p; }"), 3);
    EXPECT_EQ(run2("int main() { int x = 3; int *p = &x; *p = 7; return x; }"), 7);
    EXPECT_EQ(run2("int main() { int x = 3; int *p = &x; int **pp = &p; **pp = 9; return x; }"), 9);
    EXPECT_EQ(run2("int main() { int x = 5; return *&x; }"), 5);
    EXPECT_EQ(run2("int main() { int x = 5, *p = &x; *p += 10; (*p)++; ++*p; return x; }"), 17);
}

TEST(Pointer, PassByPointer) {
    const char* src = R"(
        void swap(int *a, int *b) { int t = *a; *a = *b; *b = t; }
        int main() { int x = 1, y = 2; swap(&x, &y); return x * 10 + y; })";
    EXPECT_EQ(run2(src), 21);
}

TEST(Pointer, Arithmetic) {
    EXPECT_EQ(run2("int main() { int a[4]; int *p = a; *(p + 2) = 5; return a[2]; }"), 5);
    EXPECT_EQ(run2("int main() { int a[4]; int *p = &a[3], *q = a; return p - q; }"), 3);
    EXPECT_EQ(run2("int main() { int a[4]; int *p = a + 4; p--; p -= 2; return p - a; }"), 1);
    EXPECT_EQ(run2("int main() { int a[4]; return (a + 1 < a + 2) + (a == &a[0]) * 10 + (a != 0) * 100; }"), 111);
    EXPECT_EQ(run2("int main() { int a[3]; int i = 2; a[i] = 4; return *(a + i) + i[a]; }"), 8);
    // !p 与 if (p)
    EXPECT_EQ(run2("int main() { int x; int *p = &x; int *q = 0; return !p * 10 + !q + (p ? 100 : 0); }"), 101);
}

TEST(Pointer, Arrays) {
    const char* src = R"(
        int main() {
            int a[10];
            for (int i = 0; i < 10; i++) a[i] = i * i;
            int s = 0;
            for (int i = 0; i < 10; i++) s += a[i];
            return s;
        })";
    EXPECT_EQ(run2(src), 285);
    const char* src2 = R"(
        int main() {
            int m[3][4];
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 4; j++)
                    m[i][j] = i * 10 + j;
            return m[2][3] + m[1][0] * 100;
        })";
    EXPECT_EQ(run2(src2), 1023);
    // 数组作为参数退化为指针
    const char* src3 = R"(
        int sum(int *p, int n) { int s = 0; while (n--) s += *p++; return s; }
        int sum2(int a[], int n) { int s = 0; for (int i = 0; i < n; i++) s += a[i]; return s; }
        int main() { int a[5]; for (int i = 0; i < 5; i++) a[i] = i + 1; return sum(a, 5) * 100 + sum2(a, 4); })";
    EXPECT_EQ(run2(src3), 1510);
}

TEST(Pointer, BubbleSort) {
    const char* src = R"(
        void sort(int *a, int n) {
            for (int i = 0; i < n; i++)
                for (int j = 0; j + 1 < n - i; j++)
                    if (a[j] > a[j + 1]) { int t = a[j]; a[j] = a[j + 1]; a[j + 1] = t; }
        }
        int main() {
            int a[6];
            a[0] = 5; a[1] = 2; a[2] = 9; a[3] = 1; a[4] = 7; a[5] = 3;
            sort(a, 6);
            int r = 0;
            for (int i = 0; i < 6; i++) r = r * 10 + a[i];
            return r == 123579;
        })";
    EXPECT_EQ(run2(src), 1);
}

TEST(Pointer, Sizeof) {
    EXPECT_EQ(run2("int main() { return sizeof(int); }"), 4);
    EXPECT_EQ(run2("int main() { return sizeof(int *); }"), 8);
    EXPECT_EQ(run2("int main() { return sizeof(int[3][5]); }"), 60);
    EXPECT_EQ(run2("int main() { int a[7]; return sizeof a; }"), 28);
    EXPECT_EQ(run2("int main() { int a[7]; return sizeof a / sizeof a[0]; }"), 7);
    EXPECT_EQ(run2("int main() { int a[2][3]; return sizeof a[1] * 10 + sizeof(a[1][2]); }"), 124);
    EXPECT_EQ(run2("int main() { int *p; return sizeof *p + sizeof p * 10; }"), 84);
    // sizeof 的操作数不求值
    EXPECT_EQ(run2("int main() { int i = 1; int n = sizeof(i++); return i * 10 + n; }"), 14);
    EXPECT_EQ(run2("int f() { return 1; } int main() { return sizeof(f() + 1); }"), 4);
    // 数组长度可以是常量表达式
    EXPECT_EQ(run2("int main() { int a[2 * 3 + sizeof(int)]; return sizeof a; }"), 40);
}

TEST(Pointer, Errors) {
    EXPECT_TRUE(compileError("int main() { int x; return *x; }").find("不是指针") != std::string::npos);
    EXPECT_TRUE(compileError("int main() { return &3; }").find("左值") != std::string::npos);
    EXPECT_TRUE(compileError("int main() { int a[3]; int b[3]; a = b; return 0; }").find("左值") != std::string::npos);
    EXPECT_TRUE(compileError("int main() { int a[3]; int *p; return a + p; }").find("无效") != std::string::npos);
    EXPECT_TRUE(compileError("int main() { int n = 3; int a[n]; return 0; }").find("常量") != std::string::npos);
    EXPECT_TRUE(compileError("int main() { int a[]; return 0; }").find("长度未知") != std::string::npos);
    EXPECT_TRUE(compileError("int main() { int *p; return 1 - p; }").find("减去指针") != std::string::npos);
}

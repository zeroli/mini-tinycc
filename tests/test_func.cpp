#include "test_framework.h"
#include "test_util.h"

#include <string>

static long long run2(const std::string& src) {
    long long a = runC(src, true);
    long long b = runC(src, false);
    EXPECT_EQ(a, b);
    return a;
}

TEST(Func, SimpleCall) {
    EXPECT_EQ(run2("int one() { return 1; } int main() { return one() + one(); }"), 2);
    EXPECT_EQ(run2("int add(int a, int b) { return a + b; } int main() { return add(3, 4); }"), 7);
    EXPECT_EQ(run2("int sub(int a, int b) { return a - b; } int main() { return sub(10, 3); }"), 7);
    // 函数定义在调用之后（需要原型）
    EXPECT_EQ(run2("int sq(int x); int main() { return sq(9); } int sq(int x) { return x * x; }"), 81);
}

TEST(Func, ManyArgs) {
    // Win64 前 4 个参数在寄存器中，其余在栈上；System V 是前 6 个
    const char* src = R"(
        int f(int a, int b, int c, int d, int e, int g, int h, int i) {
            return a + 2*b + 3*c + 4*d + 5*e + 6*g + 7*h + 8*i;
        }
        int main() { return f(1, 2, 3, 4, 5, 6, 7, 8); })";
    EXPECT_EQ(run2(src), 204);
    const char* src2 = R"(
        int last(int a, int b, int c, int d, int e) { return e - a; }
        int main() { return last(1, 0, 0, 0, 50); })";
    EXPECT_EQ(run2(src2), 49);
}

TEST(Func, ArgsAreEvaluatedExpressions) {
    // 实参中嵌套调用、寄存器中的中间值跨越调用都必须被保存
    const char* src = R"(
        int add(int a, int b) { return a + b; }
        int mul(int a, int b) { return a * b; }
        int main() {
            int x = 3;
            return x * 100 + add(mul(x, 2), add(x, 1)) * 10 + add(1, mul(2, 3)) % 7;
        })";
    EXPECT_EQ(run2(src), 400);
    // 调用前已经在寄存器里的值
    EXPECT_EQ(run2("int z() { return 0; } int main() { int a = 5; return a * 3 + z() + a * 2; }"), 25);
}

TEST(Func, Recursion) {
    EXPECT_EQ(run2("int fact(int n) { if (n <= 1) return 1; return n * fact(n - 1); } int main() { return fact(5); }"), 120);
    EXPECT_EQ(run2("int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); } int main() { return fib(20) % 256; }"), 6765 % 256);
    // 互相递归
    const char* src = R"(
        int isOdd(int n);
        int isEven(int n) { return n == 0 ? 1 : isOdd(n - 1); }
        int isOdd(int n) { return n == 0 ? 0 : isEven(n - 1); }
        int main() { return isEven(10) * 10 + isOdd(7); })";
    EXPECT_EQ(run2(src), 11);
}

TEST(Func, ParamsAreLocals) {
    EXPECT_EQ(run2("int f(int n) { n = n * 2; n++; return n; } int main() { int a = 5; return f(a) * 10 + a; }"), 115);
    EXPECT_EQ(run2("int f(int a, int b) { int t = a; a = b; b = t; return a * 10 + b; } int main() { return f(1, 2); }"), 21);
}

TEST(Func, VoidFunctions) {
    EXPECT_EQ(run2("void nop() { } int main() { nop(); return 3; }"), 3);
    EXPECT_EQ(run2("void f(int x) { if (x) return; return; } int main() { f(1); f(0); return 4; }"), 4);
    EXPECT_EQ(run2("int g(void) { return 8; } int main() { return g(); }"), 8);
}

TEST(Func, CallsInConditions) {
    const char* src = R"(
        int pos(int x) { return x > 0; }
        int main() {
            int n = 0;
            for (int i = -3; i <= 3; i++) if (pos(i) && i != 2) n++;
            return n;
        })";
    EXPECT_EQ(run2(src), 2);
}

TEST(Func, GetSymbolFromHost) {
    // 和 libtcc 一样：编译后取出函数地址，由宿主程序直接调用
    mtcc::Compiler c;
    c.compileString("int add3(int a, int b, int c) { return a + b + c; }", "lib.c");
    using Fn = int (*)(int, int, int);
    Fn f = reinterpret_cast<Fn>(c.getSymbol("add3"));
    EXPECT_TRUE(f != nullptr);
    EXPECT_EQ(f(1, 20, 300), 321);
    EXPECT_EQ(f(-5, 2, 1), -2);
}

TEST(Func, Errors) {
    EXPECT_TRUE(compileError("int f(int a) { return a; } int main() { return f(1, 2); }").find("实参个数") != std::string::npos);
    EXPECT_TRUE(compileError("int f(int a); int main() { return f(); }").find("实参个数") != std::string::npos);
    EXPECT_TRUE(compileError("int f(); int main() { return f(); }").find("未定义的符号 'f'") != std::string::npos);
    EXPECT_TRUE(compileError("int f() { return 1; } int f() { return 2; }").find("重复定义") != std::string::npos);
    EXPECT_TRUE(compileError("int f(int a); int f(int a, int b) { return 0; }").find("冲突") != std::string::npos);
    EXPECT_TRUE(compileError("void f() { return 1; }").find("void") != std::string::npos);
    EXPECT_TRUE(compileError("int f() { return; }").find("返回值") != std::string::npos);
    EXPECT_TRUE(compileError("int main() { return g(); }").find("未声明") != std::string::npos);
    EXPECT_TRUE(compileError("int main() { void x; return 0; }").find("void") != std::string::npos);
}

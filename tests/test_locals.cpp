#include "test_framework.h"
#include "test_util.h"

TEST(Locals, DeclareAndAssign) {
    EXPECT_EQ(runC("int main() { int a; a = 3; return a; }"), 3);
    EXPECT_EQ(runC("int main() { int a = 3, b = 4; return a * b + a; }"), 15);
    EXPECT_EQ(runC("int main() { int a, b, c; a = b = c = 7; return a + b + c; }"), 21);
    EXPECT_EQ(runC("int main() { int x = 10; int y = x * x - x; return y; }"), 90);
}

TEST(Locals, CompoundAssignment) {
    EXPECT_EQ(runC("int main() { int a = 10; a += 5; return a; }"), 15);
    EXPECT_EQ(runC("int main() { int a = 10; a -= 3; a *= 4; return a; }"), 28);
    EXPECT_EQ(runC("int main() { int a = 100; a /= 7; return a; }"), 14);
    EXPECT_EQ(runC("int main() { int a = 100; a %= 7; return a; }"), 2);
    EXPECT_EQ(runC("int main() { int a = 1; a <<= 5; a >>= 2; return a; }"), 8);
    EXPECT_EQ(runC("int main() { int a = 12; a &= 10; a |= 1; a ^= 3; return a; }"), 10);
    // 复合赋值表达式的值是新值
    EXPECT_EQ(runC("int main() { int a = 1; int b = (a += 2) * 10; return a + b; }"), 33);
}

TEST(Locals, IncDec) {
    EXPECT_EQ(runC("int main() { int a = 5; int b = a++; return a * 10 + b; }"), 65);
    EXPECT_EQ(runC("int main() { int a = 5; int b = ++a; return a * 10 + b; }"), 66);
    EXPECT_EQ(runC("int main() { int a = 5; int b = a--; return a * 10 + b; }"), 45);
    EXPECT_EQ(runC("int main() { int a = 5; int b = --a; return a * 10 + b; }"), 44);
    EXPECT_EQ(runC("int main() { int a = 0; a++; a++; ++a; return a; }"), 3);
}

TEST(Locals, ScopesAndShadowing) {
    EXPECT_EQ(runC("int main() { int a = 1; { int a = 2; a = a + 1; } return a; }"), 1);
    EXPECT_EQ(runC("int main() { int a = 1; { int b = 2; a = a + b; } return a; }"), 3);
}

TEST(Locals, DivisionWithManyLiveValues) {
    // 除法需要 rax/rdx，此时它们可能正被其他值占用
    EXPECT_EQ(runC("int main() { int a = 7, b = 100, c = 3;"
                   " return a + (b / c) * (a % c) + b / (a - c); }"),
              7 + 33 * 1 + 25);
    EXPECT_EQ(runC("int main() { int a = 3; return (a << a) + (a << 1) + (40 >> a); }"), 24 + 6 + 5);
}

TEST(Locals, Errors) {
    EXPECT_EQ(compileError("int main() { return x; }"), std::string("未声明的标识符 'x'"));
    EXPECT_EQ(compileError("int main() { int a; int a; }"), std::string("变量 'a' 重复定义"));
    EXPECT_EQ(compileError("int main() { 1 = 2; }"), std::string("赋值号左边不是左值"));
    EXPECT_EQ(compileError("int main() { int a; (a + 1)++; }"), std::string("++/-- 的操作数必须是左值"));
    EXPECT_EQ(compileError("int main() { { int b; } return b; }"), std::string("未声明的标识符 'b'"));
}

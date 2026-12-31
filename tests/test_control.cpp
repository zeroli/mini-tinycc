#include "test_framework.h"
#include "test_util.h"

#include <string>

// 同时在“开启/关闭常量折叠”两种模式下运行，保证真实的跳转代码也被测试到
static long long run2(const std::string& src) {
    long long a = runC(src, true);
    long long b = runC(src, false);
    EXPECT_EQ(a, b);
    return a;
}

TEST(Control, IfElse) {
    EXPECT_EQ(run2("int main() { int a = 3; if (a > 2) return 1; return 0; }"), 1);
    EXPECT_EQ(run2("int main() { int a = 1; if (a > 2) return 1; return 0; }"), 0);
    EXPECT_EQ(run2("int main() { int a = 5, r; if (a == 5) r = 10; else r = 20; return r; }"), 10);
    EXPECT_EQ(run2("int main() { int a = 6, r; if (a == 5) r = 10; else r = 20; return r; }"), 20);
    // 悬空 else 与最近的 if 结合
    EXPECT_EQ(run2("int main() { int r = 0; if (1) if (0) r = 1; else r = 2; return r; }"), 2);
    EXPECT_EQ(run2("int main() { int a = 0; if (a) return 1; else if (a + 1) return 2; else return 3; }"), 2);
    // 非比较的条件：test r, r
    EXPECT_EQ(run2("int main() { int a = 7; if (a) return 1; return 0; }"), 1);
    EXPECT_EQ(run2("int main() { int a = 7; if (!a) return 1; return 0; }"), 0);
}

TEST(Control, While) {
    EXPECT_EQ(run2("int main() { int i = 0, s = 0; while (i < 10) { s += i; i++; } return s; }"), 45);
    EXPECT_EQ(run2("int main() { int i = 0; while (0) i = 1; return i; }"), 0);
    EXPECT_EQ(run2("int main() { int n = 5, f = 1; while (n) f *= n--; return f; }"), 120);
}

TEST(Control, DoWhile) {
    EXPECT_EQ(run2("int main() { int i = 0; do i++; while (i < 5); return i; }"), 5);
    // 循环体至少执行一次
    EXPECT_EQ(run2("int main() { int i = 10; do i++; while (i < 5); return i; }"), 11);
}

TEST(Control, For) {
    EXPECT_EQ(run2("int main() { int s = 0; for (int i = 1; i <= 100; i++) s += i; return s; }"), 5050);
    EXPECT_EQ(run2("int main() { int i, s = 0; for (i = 0; i < 4; ++i) s = s * 10 + i; return s; }"), 123);
    EXPECT_EQ(run2("int main() { int i = 0; for (;;) { if (++i == 7) break; } return i; }"), 7);
    // for 中声明的变量只在循环内可见
    EXPECT_EQ(run2("int main() { int i = 42; for (int i = 0; i < 3; i++) ; return i; }"), 42);
    // 嵌套循环
    EXPECT_EQ(run2("int main() { int s = 0; for (int i = 0; i < 5; i++) for (int j = 0; j < i; j++) s++; return s; }"), 10);
}

TEST(Control, BreakContinue) {
    EXPECT_EQ(run2("int main() { int s = 0; for (int i = 0; i < 10; i++) { if (i % 2) continue; s += i; } return s; }"), 20);
    EXPECT_EQ(run2("int main() { int i = 0, s = 0; while (1) { i++; if (i > 5) break; if (i == 3) continue; s += i; } return s; }"), 12);
    EXPECT_EQ(run2("int main() { int i = 0, s = 0; do { i++; if (i == 2) continue; s += i; } while (i < 4); return s; }"), 8);
    // break 只跳出最内层循环
    EXPECT_EQ(run2("int main() { int s = 0; for (int i = 0; i < 3; i++) { for (int j = 0; ; j++) { if (j == 2) break; s++; } } return s; }"), 6);
}

TEST(Control, LogicalShortCircuit) {
    EXPECT_EQ(run2("int main() { return 1 && 2; }"), 1);
    EXPECT_EQ(run2("int main() { return 1 && 0; }"), 0);
    EXPECT_EQ(run2("int main() { return 0 || 0; }"), 0);
    EXPECT_EQ(run2("int main() { return 0 || 5; }"), 1);
    EXPECT_EQ(run2("int main() { int a = 3, b = 0; return a && b; }"), 0);
    EXPECT_EQ(run2("int main() { int a = 3, b = 4; return a < b && b < 5 && a != 0; }"), 1);
    EXPECT_EQ(run2("int main() { int a = 3, b = 4; return a > b || b > 5 || a == 3; }"), 1);
    // 短路：右侧的副作用不应发生
    EXPECT_EQ(run2("int main() { int a = 0, b = 0; a && (b = 1); return b; }"), 0);
    EXPECT_EQ(run2("int main() { int a = 1, b = 0; a || (b = 1); return b; }"), 0);
    EXPECT_EQ(run2("int main() { int a = 1, b = 0; a && (b = 1); return b; }"), 1);
    // && 与 || 混合，以及作为普通值参与运算
    EXPECT_EQ(run2("int main() { int a = 0, b = 1, c = 1; return (a || b && c) + 10 * (a && b || c); }"), 11);
    EXPECT_EQ(run2("int main() { int x = 5; return (x > 1 && x < 10) * 100 + !(x > 1 || x < 0); }"), 100);
    // 逻辑取反直接翻转条件码/跳转链
    EXPECT_EQ(run2("int main() { int a = 1, b = 2; return !(a < b); }"), 0);
    EXPECT_EQ(run2("int main() { int a = 1, b = 2; return !!(a && b); }"), 1);
    EXPECT_EQ(run2("int main() { int a = 0, b = 2; if (!(a || b)) return 1; return 2; }"), 2);
}

TEST(Control, Conditional) {
    EXPECT_EQ(run2("int main() { int a = 3; return a > 2 ? 10 : 20; }"), 10);
    EXPECT_EQ(run2("int main() { int a = 1; return a > 2 ? 10 : 20; }"), 20);
    // 右结合：a ? b : c ? d : e
    EXPECT_EQ(run2("int main() { int a = 0, c = 1; return a ? 1 : c ? 2 : 3; }"), 2);
    // 只求值被选中的分支
    EXPECT_EQ(run2("int main() { int x = 0, y = 0; 1 ? (x = 5) : (y = 6); return x * 10 + y; }"), 50);
    // 作为子表达式：其他操作数已在寄存器中
    EXPECT_EQ(run2("int main() { int a = 4, b = 7; return a + (a < b ? b : a) * 2; }"), 18);
    // 负数要正确地以 int 读回
    EXPECT_EQ(run2("int main() { int a = 0; return (a ? 3 : -5) + 6; }"), 1);
}

TEST(Control, Algorithms) {
    // 素数计数（嵌套循环 + break）
    EXPECT_EQ(run2(R"(
        int main() {
            int count = 0;
            for (int n = 2; n < 100; n++) {
                int prime = 1;
                for (int d = 2; d * d <= n; d++) {
                    if (n % d == 0) { prime = 0; break; }
                }
                if (prime) count++;
            }
            return count;
        })"), 25);
    // 最大公约数
    EXPECT_EQ(run2(R"(
        int main() {
            int a = 1071, b = 462;
            while (b != 0) { int t = a % b; a = b; b = t; }
            return a;
        })"), 21);
}

TEST(Control, Errors) {
    EXPECT_TRUE(compileError("int main() { break; }").find("break") != std::string::npos);
    EXPECT_TRUE(compileError("int main() { continue; }").find("continue") != std::string::npos);
    EXPECT_TRUE(compileError("int main() { do ; return 0; }").find("while") != std::string::npos);
}

#include "test_framework.h"
#include "test_util.h"

// 用一个表达式构造 main 并运行。分别在“开启/关闭常量折叠”两种模式下运行，
// 两者结果必须一致：前者检验编译期求值，后者检验生成的机器码。
static int evalExpr(const std::string& e) {
    std::string src = "int main() { return " + e + "; }";
    int folded = runC(src, true);
    int generated = runC(src, false);
    EXPECT_EQ(folded, generated);
    return generated;
}

TEST(Expr, ManyLiveRegistersSpill) {
    // 右结合的嵌套让很多中间值同时活跃，迫使寄存器分配器溢出到栈上
    EXPECT_EQ(evalExpr("1+(2+(3+(4+(5+(6+(7+(8+(9+(10+(11+12))))))))))"), 78);
    EXPECT_EQ(evalExpr("100/(1+(2*(3+(4*(5+(6/(7-(8%(9+(10-(11<<1)))))))))))"), 1);
}

TEST(Expr, Constants) {
    EXPECT_EQ(runC("int main() { return 42; }"), 42);
    EXPECT_EQ(runC("int main() { }"), 0);
    EXPECT_EQ(evalExpr("0x7fffffff"), 2147483647);
}

TEST(Expr, ArithmeticAndPrecedence) {
    EXPECT_EQ(evalExpr("1 + 2 * 3"), 7);
    EXPECT_EQ(evalExpr("(1 + 2) * 3"), 9);
    EXPECT_EQ(evalExpr("10 - 4 - 3"), 3); // 左结合
    EXPECT_EQ(evalExpr("100 / 7"), 14);
    EXPECT_EQ(evalExpr("100 % 7"), 2);
    EXPECT_EQ(evalExpr("-7 / 2"), -3);
    EXPECT_EQ(evalExpr("-7 % 2"), -1);
    EXPECT_EQ(evalExpr("1 << 4 | 3"), 19);
    EXPECT_EQ(evalExpr("-16 >> 2"), -4);
    EXPECT_EQ(evalExpr("0xF0 & 0x3C ^ 1"), 0x31);
}

TEST(Expr, Unary) {
    EXPECT_EQ(evalExpr("-(3 + 4)"), -7);
    EXPECT_EQ(evalExpr("~0"), -1);
    EXPECT_EQ(evalExpr("!0 + !5"), 1);
    EXPECT_EQ(evalExpr("+5"), 5);
}

TEST(Expr, Comparisons) {
    EXPECT_EQ(evalExpr("3 < 5"), 1);
    EXPECT_EQ(evalExpr("5 <= 4"), 0);
    EXPECT_EQ(evalExpr("(2 == 2) + (2 != 2) * 10"), 1);
    EXPECT_EQ(evalExpr("-1 < 1u"), 0); // 寻常算术转换：-1 变成很大的无符号数
}

TEST(Expr, Int32Wraparound) {
    // int 运算在 32 位上回绕（结果被重新规范化）
    EXPECT_EQ(evalExpr("2147483647 + 1 < 0"), 1);
}

TEST(Expr, MultipleFunctionsAndStatements) {
    EXPECT_EQ(runC("int f() { return 1; } int main() { 1 + 2; ; { return 3, 4; } }"), 4);
}

TEST(Expr, Errors) {
    EXPECT_EQ(compileError("int main() { return 1 / 0; }"), std::string("除以零"));
    EXPECT_EQ(compileError("int main() { return 1 + ; }"), std::string("此处需要表达式"));
    EXPECT_EQ(compileError("int main() { return 1 }"), std::string("此处需要 ';'，但遇到了 '}'"));
    EXPECT_EQ(compileError("int f() {} int f() {}"), std::string("函数 'f' 重复定义"));
}

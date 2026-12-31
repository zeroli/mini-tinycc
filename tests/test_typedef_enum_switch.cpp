#include "test_framework.h"
#include "test_util.h"

#include <string>

static long long run2(const std::string& src) {
    long long a = runC(src, true);
    long long b = runC(src, false);
    EXPECT_EQ(a, b);
    return a;
}

static bool hasError(const std::string& src, const std::string& msg) {
    return compileError(src).find(msg) != std::string::npos;
}

TEST(Typedef, Basic) {
    EXPECT_EQ(run2("typedef int myint; int main() { myint a = 3; return a * 2; }"), 6);
    EXPECT_EQ(run2("typedef unsigned char u8; int main() { u8 c = 300; return c; }"), 44);
    EXPECT_EQ(run2("typedef long *PL; int main() { long v = 7; PL p = &v; return *p + sizeof(PL); }"), 15);
    EXPECT_EQ(run2("typedef int A3[3]; int main() { A3 a; a[0] = 1; a[2] = 5; return sizeof(A3) + a[0] + a[2]; }"), 18);
    // 一个 typedef 声明可以定义多个名字
    EXPECT_EQ(run2("typedef int I, *PI; int main() { I x = 4; PI p = &x; return *p; }"), 4);
    // typedef 名后还能继续加声明符
    EXPECT_EQ(run2("typedef char C; int main() { C buf[4]; C *p = buf; buf[1] = 9; return p[1] + sizeof(buf); }"), 13);
    // 类型转换和 sizeof 中的 typedef 名
    EXPECT_EQ(run2("typedef unsigned char u8; int main() { int x = 511; return (u8)x + sizeof(u8); }"), 256);
}

TEST(Typedef, Struct) {
    const char* src = R"(
        typedef struct Node { int val; struct Node *next; } Node;
        typedef Node *List;
        int sum(List l) { int s = 0; while (l) { s += l->val; l = l->next; } return s; }
        int main() {
            Node a, b, c;
            a.val = 1; b.val = 20; c.val = 300;
            a.next = &b; b.next = &c; c.next = 0;
            return sum(&a);
        })";
    EXPECT_EQ(run2(src), 321);
    // 匿名结构体的 typedef
    EXPECT_EQ(run2("typedef struct { int x, y; } Pt; int main() { Pt p = {3, 4}; return p.x * p.y; }"), 12);
}

TEST(Typedef, Scope) {
    // 局部 typedef；内层作用域中用同名变量遮蔽 typedef 名
    EXPECT_EQ(run2("typedef int T; int main() { T a = 1; { long T = 5; a += T; } T b = 2; return a + b; }"), 8);
    EXPECT_EQ(run2("int main() { typedef short S; S s = 7; return s + sizeof(S); }"), 9);
    // 同一作用域中以相同类型重复 typedef 是允许的
    EXPECT_EQ(run2("typedef int T; typedef int T; int main() { T x = 3; return x; }"), 3);
}

TEST(Enum, Values) {
    EXPECT_EQ(run2("enum { A, B, C }; int main() { return A * 100 + B * 10 + C; }"), 12);
    EXPECT_EQ(run2("enum { X = 5, Y, Z = 10, W }; int main() { return X + Y + Z + W; }"), 32);
    EXPECT_EQ(run2("enum { NEG = -3, N1, N2 }; int main() { return N2 - NEG; }"), 2);
    // 枚举常量可以引用前面的枚举常量；允许最后一个逗号
    EXPECT_EQ(run2("enum { K = 4, M = K * 2, }; int main() { return M; }"), 8);
    // 枚举常量是常量表达式：可以用作数组长度与全局初始化值
    EXPECT_EQ(run2("enum { N = 6 }; int g = N + 1; int arr[N]; int main() { return sizeof(arr) + g; }"), 31);
}

TEST(Enum, AsType) {
    const char* src = R"(
        enum Color { RED, GREEN, BLUE };
        int weight(enum Color c) { return c == RED ? 1 : c == GREEN ? 2 : 3; }
        int main() {
            enum Color c = BLUE;
            enum Color d;
            d = GREEN;
            return weight(c) * 10 + weight(d) + sizeof(enum Color) * 100;
        })";
    EXPECT_EQ(run2(src), 432);
    EXPECT_EQ(run2("typedef enum { OFF, ON } Switch; int main() { Switch s = ON; return s; }"), 1);
    // 局部枚举常量遮蔽全局变量
    EXPECT_EQ(run2("int V = 100; int main() { int r = V; { enum { V = 7 }; r += V; } return r + V; }"), 207);
}

TEST(Switch, Basic) {
    const char* src = R"(
        int f(int x) {
            switch (x) {
            case 1: return 10;
            case 2: return 20;
            case 3:
            case 4: return 34;
            default: return -1;
            }
        }
        int main() { return f(1) + f(2) + f(3) + f(4) + f(9); })";
    EXPECT_EQ(run2(src), 97);
    // 穿透（fallthrough）与 break
    const char* src2 = R"(
        int f(int x) {
            int r = 0;
            switch (x) {
            case 0: r += 1;
            case 1: r += 10;
                break;
            case 2: r += 100;
            }
            return r;
        }
        int main() { return f(0) * 10000 + f(1) * 100 + f(2) + f(5); })";
    EXPECT_EQ(run2(src2), 11 * 10000 + 10 * 100 + 100);
}

TEST(Switch, DefaultInMiddle) {
    const char* src = R"(
        int f(int x) {
            int r = 0;
            switch (x) {
            case 1: r = 1; break;
            default: r = 50;
            case 2: r += 2; break;
            case 3: r = 3;
            }
            return r;
        }
        int main() { return f(1) * 1000 + f(2) * 100 + f(3) * 10 + f(7); })";
    EXPECT_EQ(run2(src), 1000 + 200 + 30 + 52);
}

TEST(Switch, NestedAndLoops) {
    const char* src = R"(
        int main() {
            int i, total = 0;
            for (i = 0; i < 6; i++) {
                switch (i % 3) {
                case 0:
                    switch (i) {
                    case 0: total += 1; break;
                    default: total += 1000;
                    }
                    break;
                case 1:
                    continue;   // continue 属于外层 for
                default:
                    total += 10;
                }
                total += 100;
            }
            return total;
        })";
    // i=0: 1+100; i=1: continue; i=2: 10+100; i=3: 1000+100; i=4: continue; i=5: 10+100
    EXPECT_EQ(run2(src), 1 + 100 + 110 + 1100 + 110);
    // 没有 default 也没有匹配：什么都不执行
    EXPECT_EQ(run2("int main() { int r = 5; switch (r) { case 1: r = 0; } return r; }"), 5);
    // switch 的体可以是任意语句
    EXPECT_EQ(run2("int main() { int r = 0; switch (2) case 2: r = 9; return r; }"), 9);
    // 枚举常量作为 case 标签
    EXPECT_EQ(run2("enum { A, B, C }; int main() { int x = C; switch (x) { case A: return 1; case B: return 2; case C: return 3; } return 0; }"), 3);
}

TEST(Switch, Types) {
    EXPECT_EQ(run2("int main() { char c = 'b'; switch (c) { case 'a': return 1; case 'b': return 2; } return 0; }"), 2);
    EXPECT_EQ(run2("int main() { char c = -1; switch (c) { case -1: return 7; case 255: return 8; } return 0; }"), 7);
    EXPECT_EQ(run2("int main() { unsigned u = 4000000000u; switch (u) { case 4000000000u: return 1; case 5: return 2; } return 0; }"), 1);
    EXPECT_EQ(run2("int main() { long v = 1L << 40; switch (v) { case 1L << 40: return 3; case 0: return 4; } return 0; }"), 3);
    EXPECT_EQ(run2("int main() { int x = -5; switch (x) { case -5: return 11; default: return 12; } }"), 11);
}

TEST(Goto, ForwardBackward) {
    const char* src = R"(
        int main() {
            int i = 0, s = 0;
        loop:
            if (i >= 5) goto done;
            s += i;
            i++;
            goto loop;
        done:
            return s;
        })";
    EXPECT_EQ(run2(src), 10);
    // 跳出多层循环
    const char* src2 = R"(
        int main() {
            int i, j;
            for (i = 0; i < 10; i++)
                for (j = 0; j < 10; j++)
                    if (i * j == 42) goto found;
            return -1;
        found:
            return i * 10 + j;
        })";
    EXPECT_EQ(run2(src2), 67);
    // 标签与 typedef 名处在不同的名字空间
    EXPECT_EQ(run2("typedef int T; int main() { goto T; return 1; T: return 2; }"), 2);
}

TEST(TypedefEnumSwitch, DocExample) {
    const char* src = R"(
        typedef struct Node { int val; struct Node *next; } Node;
        typedef Node *List;
        enum Op { ADD, SUB, MUL = 10, DIV };
        int apply(enum Op op, int a, int b) {
            switch (op) {
            case ADD: return a + b;
            case SUB: return a - b;
            case MUL: return a * b;
            default:  break;
            }
            return b ? a / b : 0;
        }
        int main() {
            int i = 0;
        again:
            if (++i < 3) goto again;
            return apply(MUL, i, 7);
        })";
    EXPECT_EQ(run2(src), 21);
}

TEST(TypedefEnumSwitch, Errors) {
    EXPECT_TRUE(hasError("int main() { switch (1) { case 1: case 1: ; } return 0; }", "重复"));
    EXPECT_TRUE(hasError("int main() { case 1: return 0; }", "case 不在 switch 中"));
    EXPECT_TRUE(hasError("int main() { default: return 0; }", "default 不在 switch 中"));
    EXPECT_TRUE(hasError("int main() { switch (1) { default: ; default: ; } return 0; }", "多个 default"));
    EXPECT_TRUE(hasError("int main() { int x = 1; switch (x) { case x: ; } return 0; }", "常量表达式"));
    EXPECT_TRUE(hasError("int main() { int *p = 0; switch (p) { } return 0; }", "整数类型"));
    EXPECT_TRUE(hasError("int main() { goto nowhere; return 0; }", "标签 'nowhere' 未定义"));
    EXPECT_TRUE(hasError("int main() { L: ; L: ; return 0; }", "重复定义"));
    EXPECT_TRUE(hasError("typedef int T; int main() { return T; }", "类型名"));
    EXPECT_TRUE(hasError("typedef int T; typedef long T;", "重复定义"));
    EXPECT_TRUE(hasError("typedef int T = 3;", "初始化"));
    EXPECT_TRUE(hasError("enum { A, A };", "重复定义"));
    EXPECT_TRUE(hasError("int main() { enum E e; return 0; }", "未定义"));
    EXPECT_TRUE(hasError("struct S { int x; }; enum S e;", "不同种类"));
    EXPECT_TRUE(hasError("enum E { A }; struct E *p;", "不同种类"));
    EXPECT_TRUE(hasError("enum { BIG = 3000000000 };", "超出 int 范围"));
    EXPECT_TRUE(hasError("int main() { int x; break; }", "break"));
}

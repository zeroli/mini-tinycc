#include "test_framework.h"
#include "test_util.h"

#include <string>

static long long run2(const std::string& src) {
    long long a = runC(src, true);
    long long b = runC(src, false);
    EXPECT_EQ(a, b);
    return a;
}

TEST(Struct, LayoutAndSizeof) {
    EXPECT_EQ(run2("struct P { int x; int y; }; int main() { return sizeof(struct P); }"), 8);
    // 对齐填充：char 后面的 long 要对齐到 8
    EXPECT_EQ(run2("struct S { char c; long l; char d; }; int main() { return sizeof(struct S); }"), 24);
    EXPECT_EQ(run2("struct S { char a; short b; char c; int d; }; int main() { return sizeof(struct S); }"), 12);
    EXPECT_EQ(run2("struct S { char s[5]; }; int main() { return sizeof(struct S); }"), 5);
    EXPECT_EQ(run2("union U { char c; int i; long l; }; int main() { return sizeof(union U); }"), 8);
    EXPECT_EQ(run2("union U { char c[9]; int i; }; int main() { return sizeof(union U); }"), 12);
    EXPECT_EQ(run2("struct A { int x; struct B { char c; long y; } b; }; int main() { return sizeof(struct A) + sizeof(struct B) * 100; }"), 1624);
    // 成员偏移：用 &s.m - &s 观察
    EXPECT_EQ(run2("struct S { char c; int i; long l; }; int main() { struct S s; return (char*)&s.l - (char*)&s; }"), 8);
}

TEST(Struct, MemberAccess) {
    EXPECT_EQ(run2("struct P { int x; int y; }; int main() { struct P p; p.x = 3; p.y = 4; return p.x * 10 + p.y; }"), 34);
    EXPECT_EQ(run2("struct P { int x; int y; }; int main() { struct P p; struct P *q = &p; q->x = 5; q->y = q->x + 1; return p.x + p.y; }"), 11);
    EXPECT_EQ(run2("struct P { char c; short s; long l; }; int main() { struct P p; p.c = -1; p.s = 300; p.l = 1L << 33; return p.c + p.s + (p.l >> 32); }"), 301);
    // 复合赋值与自增
    EXPECT_EQ(run2("struct C { int n; }; int main() { struct C c; c.n = 1; c.n += 5; c.n++; ++c.n; return c.n; }"), 8);
    // 嵌套结构体与数组成员
    const char* src = R"(
        struct Pt { int x, y; };
        struct Rect { struct Pt tl; struct Pt br; int tags[3]; };
        int main() {
            struct Rect r;
            r.tl.x = 1; r.tl.y = 2; r.br.x = 10; r.br.y = 20;
            r.tags[0] = 7; r.tags[2] = 9;
            struct Pt *p = &r.br;
            int *t = r.tags;
            return (p->x - r.tl.x) * (r.br.y - r.tl.y) + t[0] + r.tags[2];
        })";
    EXPECT_EQ(run2(src), 9 * 18 + 16);
    // 结构体数组
    const char* src2 = R"(
        struct Item { int id; int qty; };
        int main() {
            struct Item items[4];
            int i;
            for (i = 0; i < 4; i++) { items[i].id = i; items[i].qty = i * i; }
            int sum = 0;
            struct Item *it = items;
            for (i = 0; i < 4; i++, it++) sum += it->qty * 10 + it->id;
            return sum;
        })";
    EXPECT_EQ(run2(src2), 146);
}

TEST(Struct, Union) {
    // 联合体所有成员共享同一地址：观察小端字节序
    EXPECT_EQ(run2("union U { int i; char c[4]; }; int main() { union U u; u.i = 0x01020304; return u.c[0] * 10 + u.c[3]; }"), 41);
    EXPECT_EQ(run2("union U { long l; int i; }; int main() { union U u; u.l = -1; u.i = 0; return u.l == 0xFFFFFFFF00000000; }"), 1);
}

TEST(Struct, LinkedList) {
    const char* src = R"(
        struct Node { int val; struct Node *next; };
        int sum(struct Node *n) {
            int s = 0;
            while (n) { s += n->val; n = n->next; }
            return s;
        }
        int main() {
            struct Node a, b, c;
            a.val = 1; b.val = 20; c.val = 300;
            a.next = &b; b.next = &c; c.next = 0;
            return sum(&a) + a.next->next->val;
        })";
    EXPECT_EQ(run2(src), 621);
    // 先声明后定义（不完整类型）
    const char* src2 = R"(
        struct T;
        struct T *make(struct T *p);
        struct T { int v; };
        struct T *make(struct T *p) { p->v = 42; return p; }
        int main() { struct T t; return make(&t)->v; })";
    EXPECT_EQ(run2(src2), 42);
}

TEST(Struct, Assignment) {
    EXPECT_EQ(run2("struct P { int x; int y; }; int main() { struct P a, b; a.x = 1; a.y = 2; b = a; a.x = 9; return b.x * 10 + b.y; }"), 12);
    // 大小不是 8 的倍数的结构体：按 8/4/2/1 分块拷贝
    const char* src = R"(
        struct S { char s[15]; };
        int main() {
            struct S a, b, c;
            int i;
            for (i = 0; i < 15; i++) a.s[i] = i + 1;
            c = b = a;
            int sum = 0;
            for (i = 0; i < 15; i++) sum += b.s[i] + c.s[i];
            return sum;
        })";
    EXPECT_EQ(run2(src), 240);
    // 通过指针赋值、数组元素之间赋值
    EXPECT_EQ(run2("struct P { long a, b; }; int main() { struct P arr[3]; struct P *p = arr; arr[0].a = 5; arr[0].b = 6; p[2] = arr[0]; return arr[2].a * 10 + arr[2].b; }"), 56);
    EXPECT_EQ(run2("struct P { int x; }; struct P g; int main() { struct P l; l.x = 77; g = l; return g.x; }"), 77);
}

TEST(Struct, Initializers) {
    EXPECT_EQ(run2("struct P { int x; int y; }; int main() { struct P p = {3, 4}; return p.x * 10 + p.y; }"), 34);
    EXPECT_EQ(run2("struct P { int x; int y; int z; }; int main() { struct P p = {7}; return p.x + p.y + p.z; }"), 7);
    EXPECT_EQ(run2("struct P { int x; int y; }; int main() { struct P a = {1, 2}; struct P b = a; return b.y; }"), 2);
    EXPECT_EQ(run2("struct P { int x; int y; }; struct P g = {5, 6}; int main() { return g.x * g.y; }"), 30);
    const char* src = R"(
        struct Op { char *name; int prec; };
        struct Op ops[] = { {"+", 1}, {"*", 2}, {"^", 3} };
        int main() {
            return sizeof(ops) / sizeof(ops[0]) * 100 + ops[1].name[0] + ops[2].prec;
        })";
    EXPECT_EQ(run2(src), 300 + '*' + 3);
    EXPECT_EQ(run2("struct S { int a[3]; char c; }; int main() { struct S s = {{1, 2, 3}, 4}; return s.a[2] * 10 + s.c; }"), 34);
    EXPECT_EQ(run2("union U { int i; char c; }; union U u = {258}; int main() { return u.c; }"), 2);
}

TEST(Struct, Scope) {
    // 标签有自己的作用域；与变量名不冲突
    const char* src = R"(
        struct S { int a; };
        int main() {
            struct S S;
            S.a = 1;
            {
                struct S { long b; int c; };
                struct S inner;
                inner.c = 10;
                S.a += inner.c + sizeof(struct S);
            }
            return S.a + sizeof(struct S);
        })";
    EXPECT_EQ(run2(src), 1 + 10 + 16 + 4);
    EXPECT_EQ(run2("int main() { struct { int x; char y; } anon; anon.x = 3; return anon.x + sizeof(anon); }"), 11);
}

TEST(Struct, DocExample) {
    const char* src = R"(
        struct Node { int val; struct Node *next; };
        union U { int i; char c[4]; };
        struct Op { char *name; int prec; } ops[] = { {"+", 1}, {"*", 2} };
        int sum(struct Node *n) { int s = 0; while (n) { s += n->val; n = n->next; } return s; }
        int main() {
            struct Node a = {1, 0}, b;
            b = a;
            b.next = &a;
            return sum(&b) + sizeof(union U) + ops[1].prec;
        })";
    EXPECT_EQ(run2(src), 8);
}

TEST(Struct, Errors) {
    EXPECT_TRUE(compileError("struct P { int x; }; int main() { struct P p; return p.z; }").find("没有名为 'z'") != std::string::npos);
    EXPECT_TRUE(compileError("int main() { int x; return x.y; }").find("'.' 的左边") != std::string::npos);
    EXPECT_TRUE(compileError("struct P { int x; }; int main() { struct P p; return p->x; }").find("'->' 的左边") != std::string::npos);
    EXPECT_TRUE(compileError("struct T; int main() { struct T t; return 0; }").find("不完整") != std::string::npos);
    EXPECT_TRUE(compileError("struct T; int main() { return sizeof(struct T); }").find("不完整") != std::string::npos);
    EXPECT_TRUE(compileError("struct P { int x; int x; };").find("重复") != std::string::npos);
    EXPECT_TRUE(compileError("struct P { int x; }; struct P { int y; };").find("重复定义") != std::string::npos);
    EXPECT_TRUE(compileError("struct P { int x; }; union P *u;").find("不同种类") != std::string::npos);
    EXPECT_TRUE(compileError("struct A { int x; }; struct B { int x; }; int main() { struct A a; struct B b; a = b; return 0; }").find("无法把") != std::string::npos);
    EXPECT_TRUE(compileError("struct P { int x; }; int f(struct P p) { return 0; }").find("结构体") != std::string::npos);
    EXPECT_TRUE(compileError("struct P { int x; }; int main() { struct P p; return p + 1; }").find("无效") != std::string::npos);
    EXPECT_TRUE(compileError("struct P { struct P inner; };").find("不完整") != std::string::npos);
}

// fib.c —— 递归与循环两种方式计算斐波那契数
#include <stdio.h>

int fib_rec(int n) { return n < 2 ? n : fib_rec(n - 1) + fib_rec(n - 2); }

long long fib_loop(int n) {
    long long a = 0, b = 1;
    while (n-- > 0) {
        long long t = a + b;
        a = b;
        b = t;
    }
    return a;
}

int main(void) {
    for (int i = 0; i <= 20; i += 5) printf("fib_rec(%d) = %d\n", i, fib_rec(i));
    // Windows 上 long 是 32 位，64 位整数要用 %lld
    printf("fib_loop(90) = %lld\n", fib_loop(90));
    return 0;
}
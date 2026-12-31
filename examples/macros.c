// macros.c —— 预处理器演示：试试 minitcc -E examples/macros.c 查看展开结果
#include <stdio.h>

#define SQUARE(x) ((x) * (x))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define STR(x) #x
#define XSTR(x) STR(x)
#define CAT(a, b) a##b
#define LOG(fmt, ...) printf("[%s:%d] " fmt "\n", __FILE__, __LINE__, __VA_ARGS__)

#ifndef VERSION
#define VERSION 3
#endif

int CAT(value_, 1) = 10;

int main(void) {
    LOG("SQUARE(5) = %d", SQUARE(5));
    LOG("MAX(3, 9) = %d", MAX(3, 9));
    LOG("STR(a + b) = %s, XSTR(VERSION) = %s", STR(a + b), XSTR(VERSION));
    LOG("value_1 = %d", value_1);
#if VERSION >= 3 && defined(__MINITCC__)
    LOG("%s", "由 mini-tinycc 编译，VERSION >= 3");
#else
    LOG("%s", "VERSION < 3");
#endif
    return 0;
}
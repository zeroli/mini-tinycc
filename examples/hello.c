// hello.c —— 最简单的程序：minitcc -run examples/hello.c
#include <stdio.h>

int main(int argc, char **argv) {
    printf("你好，mini-tinycc！\n");
    printf("argv[0] = %s，共 %d 个参数\n", argv[0], argc);
    for (int i = 1; i < argc; i++) printf("  argv[%d] = %s\n", i, argv[i]);
    return 0;
}
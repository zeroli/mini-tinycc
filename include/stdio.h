/* stdio.h —— mini-tinycc 自带的精简头文件
 * 函数本身来自宿主的 C 运行库（Windows: msvcrt.dll；Linux: libc）。
 * 注意：Windows 的 C 库中 long 是 32 位，打印本项目的 long 请用 %lld。
 */
#ifndef _MINITCC_STDIO_H
#define _MINITCC_STDIO_H

#include <stddef.h>

#define EOF (-1)

int printf(const char *fmt, ...);
int sprintf(char *buf, const char *fmt, ...);
int puts(const char *s);
int putchar(int c);
int getchar(void);
int fflush(void *stream);

#endif

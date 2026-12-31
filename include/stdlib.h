/* stdlib.h —— mini-tinycc 自带的精简头文件 */
#ifndef _MINITCC_STDLIB_H
#define _MINITCC_STDLIB_H

#include <stddef.h>

#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#ifdef _WIN32
#define RAND_MAX 32767
#else
#define RAND_MAX 2147483647
#endif

void *malloc(size_t n);
void *calloc(size_t n, size_t size);
void *realloc(void *p, size_t n);
void free(void *p);
int atoi(const char *s);
int abs(int x);
int rand(void);
void srand(unsigned seed);
void exit(int status);

#endif

/* stddef.h —— mini-tinycc 自带的精简头文件 */
#ifndef _MINITCC_STDDEF_H
#define _MINITCC_STDDEF_H

typedef unsigned long size_t; /* 本项目中 long 是 64 位 */
typedef long ptrdiff_t;

#define NULL ((void *)0)
#define offsetof(type, member) ((size_t)&((type *)0)->member)

#endif

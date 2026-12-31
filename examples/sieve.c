// sieve.c —— 埃拉托斯特尼筛法，演示 malloc / memset / 指针运算
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LIMIT 100

int main(void) {
    char *composite = malloc(LIMIT + 1);
    memset(composite, 0, LIMIT + 1);
    int count = 0;
    for (int i = 2; i <= LIMIT; i++) {
        if (composite[i]) continue;
        printf("%d ", i);
        count++;
        for (int j = i * i; j <= LIMIT; j += i) composite[j] = 1;
    }
    printf("\n%d 以内共有 %d 个素数\n", LIMIT, count);
    free(composite);
    return 0;
}
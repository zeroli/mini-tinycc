// queens.c —— 八皇后：回溯、全局数组、位运算
#include <stdio.h>

#define N 8

int solutions;
int board[N];

// cols / diag1 / diag2 用位掩码记录被占用的列与两条对角线
void solve(int row, int cols, int diag1, int diag2) {
    if (row == N) {
        if (++solutions == 1) {
            printf("第一个解:\n");
            for (int r = 0; r < N; r++) {
                for (int c = 0; c < N; c++) putchar(board[r] == c ? 'Q' : '.');
                putchar('\n');
            }
        }
        return;
    }
    for (int c = 0; c < N; c++) {
        int d1 = 1 << (row + c), d2 = 1 << (row - c + N - 1);
        if ((cols & (1 << c)) || (diag1 & d1) || (diag2 & d2)) continue;
        board[row] = c;
        solve(row + 1, cols | (1 << c), diag1 | d1, diag2 | d2);
    }
}

int main(void) {
    solve(0, 0, 0, 0);
    printf("%d 皇后共有 %d 个解\n", N, solutions);
    return 0;
}
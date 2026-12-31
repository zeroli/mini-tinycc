// calc.c —— 递归下降的四则运算计算器：enum、switch、字符处理
// 用法: minitcc -run examples/calc.c "2 * (3 + 4) - 10 / 3"
#include <stdio.h>
#include <ctype.h>

enum Kind { NUM, OP, END, BAD };

const char *p;
enum Kind kind;
int num;
char op;

void next(void) {
    while (isspace(*p)) p++;
    if (*p == 0) {
        kind = END;
    } else if (isdigit(*p)) {
        num = 0;
        while (isdigit(*p)) num = num * 10 + (*p++ - '0');
        kind = NUM;
    } else {
        switch (*p) {
        case '+': case '-': case '*': case '/': case '(': case ')':
            op = *p++;
            kind = OP;
            break;
        default:
            kind = BAD;
        }
    }
}

int expr(void);

int primary(void) {
    if (kind == NUM) {
        int v = num;
        next();
        return v;
    }
    if (kind == OP && op == '-') {
        next();
        return -primary();
    }
    if (kind == OP && op == '(') {
        next();
        int v = expr();
        if (kind != OP || op != ')') printf("缺少 ')'\n");
        next();
        return v;
    }
    printf("语法错误\n");
    return 0;
}

int term(void) {
    int v = primary();
    while (kind == OP && (op == '*' || op == '/')) {
        char o = op;
        next();
        int r = primary();
        v = o == '*' ? v * r : v / r;
    }
    return v;
}

int expr(void) {
    int v = term();
    while (kind == OP && (op == '+' || op == '-')) {
        char o = op;
        next();
        int r = term();
        v = o == '+' ? v + r : v - r;
    }
    return v;
}

int main(int argc, char **argv) {
    p = argc > 1 ? argv[1] : "2 * (3 + 4) - 10 / 3";
    printf("%s = ", p);
    next();
    printf("%d\n", expr());
    return 0;
}
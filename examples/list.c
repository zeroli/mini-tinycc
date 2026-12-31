// list.c —— 单向链表：struct、typedef、指针的指针、动态内存
#include <stdio.h>
#include <stdlib.h>

typedef struct Node {
    int value;
    struct Node *next;
} Node;

// 按升序插入：用指向"next 指针"的指针，可以避免对表头做特殊处理
void insert_sorted(Node **head, int v) {
    Node **p = head;
    while (*p && (*p)->value < v) p = &(*p)->next;
    Node *n = malloc(sizeof(Node));
    n->value = v;
    n->next = *p;
    *p = n;
}

void reverse(Node **head) {
    Node *prev = NULL, *cur = *head;
    while (cur) {
        Node *next = cur->next;
        cur->next = prev;
        prev = cur;
        cur = next;
    }
    *head = prev;
}

void print_list(const char *title, Node *n) {
    printf("%s:", title);
    for (; n; n = n->next) printf(" %d", n->value);
    printf("\n");
}

int main(void) {
    Node *head = NULL;
    int data[] = {42, 7, 19, 3, 88, 25};
    for (int i = 0; i < sizeof(data) / sizeof(data[0]); i++) insert_sorted(&head, data[i]);
    print_list("排序后", head);
    reverse(&head);
    print_list("反转后", head);
    while (head) {
        Node *next = head->next;
        free(head);
        head = next;
    }
    return 0;
}
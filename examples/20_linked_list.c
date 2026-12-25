// A linked list on the heap: malloc, insert, delete, reverse, recursion
#include <stdio.h>
#include <stdlib.h>

struct node {
    int data;
    struct node *next;
};

struct node *append(struct node *head, int v) {
    struct node *n = (struct node *)malloc(sizeof(struct node));
    n->data = v;
    n->next = NULL;
    if (head == NULL) return n;
    struct node *p = head;
    while (p->next != NULL) p = p->next;
    p->next = n;
    return head;
}

struct node *reverse(struct node *h) {
    struct node *prev = NULL, *next;
    while (h) { next = h->next; h->next = prev; prev = h; h = next; }
    return prev;
}

struct node *removeValue(struct node *h, int v) {
    struct node **pp = &h;
    while (*pp) {
        if ((*pp)->data == v) { struct node *d = *pp; *pp = d->next; free(d); }
        else pp = &(*pp)->next;
    }
    return h;
}

void print(struct node *p) {
    for (; p; p = p->next) printf("%d -> ", p->data);
    printf("NULL\n");
}

int length(struct node *h) { return h == NULL ? 0 : 1 + length(h->next); }

int main() {
    struct node *list = NULL;
    for (int i = 1; i <= 5; i++) list = append(list, i * 10);
    print(list);
    list = reverse(list);
    print(list);
    list = removeValue(list, 30);
    print(list);
    printf("length = %d\n", length(list));
    return 0;
}

#include <stdio.h>
#include <stdlib.h>
struct node { int data; struct node *next; };
struct node *push(struct node *head, int v) {
    struct node *n = (struct node *)malloc(sizeof(struct node));
    n->data = v; n->next = head;
    return n;
}
struct node *append(struct node *head, int v) {
    struct node *n = malloc(sizeof(struct node));
    n->data = v; n->next = NULL;
    if (head == NULL) return n;
    struct node *p = head;
    while (p->next != NULL) p = p->next;
    p->next = n;
    return head;
}
void print(struct node *p) { while (p) { printf("%d -> ", p->data); p = p->next; } printf("NULL\n"); }
struct node *reverse(struct node *h) {
    struct node *prev = NULL, *next;
    while (h) { next = h->next; h->next = prev; prev = h; h = next; }
    return prev;
}
struct node *removeVal(struct node *h, int v) {
    struct node **pp = &h;
    while (*pp) { if ((*pp)->data == v) { struct node *d = *pp; *pp = d->next; free(d); } else pp = &(*pp)->next; }
    return h;
}
int length(struct node *h) { return h == NULL ? 0 : 1 + length(h->next); }
int main() {
    struct node *list = NULL;
    int i;
    for (i = 1; i <= 5; i++) list = append(list, i * 10);
    list = push(list, 5);
    print(list);
    list = reverse(list);
    print(list);
    list = removeVal(list, 30);
    print(list);
    printf("length=%d\n", length(list));
    return 0;
}

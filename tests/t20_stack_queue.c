#include <stdio.h>
#define MAX 10
typedef struct { int items[MAX]; int top; } Stack;
typedef struct { int items[MAX]; int front, rear, size; } Queue;
void push(Stack *s, int v) { if (s->top == MAX - 1) { printf("overflow\n"); return; } s->items[++s->top] = v; }
int pop(Stack *s) { if (s->top < 0) { printf("underflow\n"); return -1; } return s->items[s->top--]; }
void enq(Queue *q, int v) { q->items[q->rear] = v; q->rear = (q->rear + 1) % MAX; q->size++; }
int deq(Queue *q) { int v = q->items[q->front]; q->front = (q->front + 1) % MAX; q->size--; return v; }
int evalPostfix(const char *e) {
    Stack s; s.top = -1;
    for (; *e; e++) {
        if (*e >= '0' && *e <= '9') push(&s, *e - '0');
        else { int b = pop(&s), a = pop(&s); push(&s, *e == '+' ? a + b : *e == '-' ? a - b : *e == '*' ? a * b : a / b); }
    }
    return pop(&s);
}
int main() {
    Stack s; s.top = -1;
    int i;
    for (i = 1; i <= 4; i++) push(&s, i * i);
    while (s.top >= 0) printf("%d ", pop(&s));
    pop(&s);
    Queue q = {{0}, 0, 0, 0};
    for (i = 0; i < 5; i++) enq(&q, i + 100);
    int d1 = deq(&q), d2 = deq(&q);
    printf("%d %d size=%d\n", d1, d2, q.size);
    printf("postfix=%d\n", evalPostfix("23*54*+9-"));
    return 0;
}

// Type errors with pointers, arrays and structs: every one is listed
#include <stdio.h>
struct P { int x; };
int add(int a, int b) { return a + b; }

int main() {
    int a[5], i = 0, *p;
    float f = 2.5;
    struct P s;
    a = 5;
    p = f;
    i = add(1);
    s.y = 3;
    i = s->x;
    scanf("%d", i);
    printf("%d\n", f);
    i = a[2.5];
    i = *i;
    a[7] = 1;
    switch (f) { case 1: break; }
    return 0;
}

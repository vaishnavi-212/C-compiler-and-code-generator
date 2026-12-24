#include <stdio.h>
enum Color { RED, GREEN = 5, BLUE };
typedef enum { MON = 1, TUE, WED } Day;
union Value { int i; float f; char c[4]; };
int main() {
    enum Color c = BLUE;
    Day d = WED;
    printf("%d %d %d %d\n", RED, GREEN, c, d);
    union Value v;
    v.i = 65;
    printf("%c size=%d\n", v.c[0], (int)sizeof(union Value));
    v.f = 1.0;
    printf("bits=%d\n", v.i);
    switch (c) { case RED: printf("red\n"); break; case BLUE: printf("blue\n"); break; default: printf("other\n"); }
    return 0;
}

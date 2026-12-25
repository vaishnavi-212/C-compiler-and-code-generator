// The preprocessor, enums, unions and bitwise operators
#include <stdio.h>
#define SQUARE(x) ((x) * (x))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define BIT(n) (1 << (n))
#define DEBUG 1

enum Color { RED, GREEN = 5, BLUE };
union Value { int i; float f; char c[4]; };

int popcount(int x) {
    int c = 0;
    while (x) { c += x & 1; x >>= 1; }
    return c;
}

int main() {
    printf("SQUARE(1 + 2) = %d, MAX(17, 42) = %d\n", SQUARE(1 + 2), MAX(17, 42));
#if DEBUG
    printf("debug build\n");
#endif
    enum Color c = BLUE;
    printf("RED = %d, GREEN = %d, BLUE = %d\n", RED, GREEN, c);
    union Value v;
    v.i = 0x41424344;
    printf("bytes of the int: %c%c%c%c\n", v.c[3], v.c[2], v.c[1], v.c[0]);
    int flags = BIT(0) | BIT(3) | BIT(5);
    flags &= ~BIT(0);
    printf("flags = 0x%x, bits set = %d, 0x5A ^ 0x0F = 0x%X\n", flags, popcount(flags), 0x5A ^ 0x0F);
    printf("-16 >> 2 = %d, 1 << 10 = %d\n", -16 >> 2, 1 << 10);
    return 0;
}

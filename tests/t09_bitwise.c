#include <stdio.h>
int popcount(int x) { int c = 0; while (x) { c += x & 1; x >>= 1; } return c; }
int main() {
    int a = 0x5A, b = 0x0F;
    printf("%d %d %d %d\n", a & b, a | b, a ^ b, ~a);
    printf("%d %d %d\n", 1 << 10, 1024 >> 3, -16 >> 2);
    printf("%x %X %o\n", 255, 3054, 8);
    printf("pop=%d %d\n", popcount(255), popcount(0x1234));
    int n = 64;
    printf("pow2=%d %d\n", (n & (n - 1)) == 0, (60 & 59) == 0);
    int flags = 0;
    flags |= 1 << 3; flags |= 1 << 0; flags &= ~(1 << 0); flags ^= 0xF0;
    printf("flags=%d\n", flags);
    int x = 6, y = 9;
    x ^= y; y ^= x; x ^= y;
    printf("x=%d y=%d\n", x, y);
    printf("%d\n", (a >> 4) & 0xF);
    return 0;
}

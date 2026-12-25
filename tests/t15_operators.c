#include <stdio.h>
int main() {
    int a = 5, b = 10, c;
    c = a > b ? a : b;
    printf("max=%d\n", c);
    a += 3; b -= 2; a *= 2; b /= 3; a %= 7;
    printf("%d %d\n", a, b);
    int x = 5, y;
    y = x++;
    y += ++x;
    printf("x=%d y=%d\n", x, y);
    int i = 0, j = (i++, i++, i + 10);
    printf("i=%d j=%d\n", i, j);
    printf("%d %d %d\n", 7 / 2, -7 / 2, -7 % 2);
    printf("%d %d %d\n", !5, !0, !!42);
    printf("%d\n", 3 + 4 * 5 - 6 / 2 % 4);
    printf("%d %d\n", (1 < 2) == 1, 5 > 3 > 1);
    int n = 15;
    printf("%s\n", n % 15 == 0 ? "FizzBuzz" : n % 3 == 0 ? "Fizz" : "other");
    char ch = 'A';
    ch += 2;
    printf("%c %d\n", ch, ch);
    int z = 0;
    if (z == 0 || 10 / z > 1) printf("short-circuit ok\n");
    if (z != 0 && 10 / z > 1) printf("bad\n"); else printf("and ok\n");
    return 0;
}

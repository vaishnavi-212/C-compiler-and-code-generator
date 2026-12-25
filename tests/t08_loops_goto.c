#include <stdio.h>
int main() {
    int i = 0, s = 0;
    do { s += i; i++; } while (i <= 10);
    printf("do-while sum=%d\n", s);
    int n = 0;
    do n++; while (n < 0);
    printf("n=%d\n", n);
    for (i = 0; i < 5; i++) {
        int j;
        for (j = 0; j < 5; j++) {
            if (j == 3) break;
            if ((i + j) % 2) continue;
            printf("(%d,%d)", i, j);
        }
    }
    printf("\n");
    i = 0;
loop:
    if (i < 5) { printf("%d ", i); i++; goto loop; }
    printf("\n");
    int found = 0;
    for (i = 0; i < 10; i++) for (s = 0; s < 10; s++) if (i * s == 42) { found = 1; goto done; }
done:
    printf("found=%d i=%d s=%d\n", found, i, s);
    int k = 10;
    while (k --> 0) if (k % 3 == 0) printf("%d ", k);
    printf("\n");
    for (;;) { k++; if (k > 3) break; }
    printf("k=%d\n", k);
    return 0;
}

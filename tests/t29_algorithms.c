#include <stdio.h>
int isPrime(int n) { if (n < 2) return 0; for (int i = 2; i * i <= n; i++) if (n % i == 0) return 0; return 1; }
int reverseNum(int n) { int r = 0; while (n > 0) { r = r * 10 + n % 10; n /= 10; } return r; }
int isArmstrong(int n) { int s = 0, t = n; while (t) { int d = t % 10; s += d * d * d; t /= 10; } return s == n; }
void toBinary(int n) { if (n > 1) toBinary(n / 2); printf("%d", n % 2); }
int main() {
    int i;
    for (i = 1; i <= 30; i++) if (isPrime(i)) printf("%d ", i);
    printf("\n%d %d\n", reverseNum(12345), reverseNum(1200));
    for (i = 100; i < 1000; i++) if (isArmstrong(i)) printf("%d ", i);
    printf("\n");
    toBinary(37); printf("\n");
    int a = 0, b = 1, c, n = 10;
    for (i = 0; i < n; i++) { printf("%d ", a); c = a + b; a = b; b = c; }
    printf("\n");
    int rows = 4;
    for (i = 1; i <= rows; i++) { int j; for (j = 1; j <= rows - i; j++) printf(" "); for (j = 1; j <= 2 * i - 1; j++) printf("*"); printf("\n"); }
    return 0;
}

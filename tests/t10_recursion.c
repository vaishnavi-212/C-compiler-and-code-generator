#include <stdio.h>
int fact(int n) { return n <= 1 ? 1 : n * fact(n - 1); }
int fib(int n) { if (n < 2) return n; return fib(n - 1) + fib(n - 2); }
int gcd(int a, int b) { return b == 0 ? a : gcd(b, a % b); }
int moves = 0;
void hanoi(int n, char from, char to, char via) {
    if (n == 0) return;
    hanoi(n - 1, from, via, to);
    moves++;
    if (n == 3) printf("move disk 3 %c->%c\n", from, to);
    hanoi(n - 1, via, to, from);
}
int power(int b, int e) { if (e == 0) return 1; int h = power(b, e / 2); return e % 2 ? h * h * b : h * h; }
int sumDigits(int n) { return n == 0 ? 0 : n % 10 + sumDigits(n / 10); }
int ack(int m, int n) { if (m == 0) return n + 1; if (n == 0) return ack(m - 1, 1); return ack(m - 1, ack(m, n - 1)); }
int main() {
    printf("%d %d %d\n", fact(10), fib(20), gcd(84, 36));
    hanoi(4, 'A', 'C', 'B');
    printf("moves=%d\n", moves);
    printf("%d %d %d\n", power(3, 10), sumDigits(98765), ack(2, 3));
    return 0;
}

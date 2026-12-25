#include <stdio.h>
int bsearch_(int a[], int n, int key) {
    int lo = 0, hi = n - 1;
    while (lo <= hi) { int mid = lo + (hi - lo) / 2; if (a[mid] == key) return mid; if (a[mid] < key) lo = mid + 1; else hi = mid - 1; }
    return -1;
}
int main() {
    int a[] = {2, 5, 8, 12, 16, 23, 38, 56, 72, 91};
    printf("%d %d %d\n", bsearch_(a, 10, 23), bsearch_(a, 10, 2), bsearch_(a, 10, 7));
    char sieve[101];
    int i, j, count = 0;
    for (i = 0; i <= 100; i++) sieve[i] = 1;
    sieve[0] = sieve[1] = 0;
    for (i = 2; i * i <= 100; i++) if (sieve[i]) for (j = i * i; j <= 100; j += i) sieve[j] = 0;
    for (i = 0; i <= 100; i++) if (sieve[i]) { count++; if (i > 80) printf("%d ", i); }
    printf("\ncount=%d\n", count);
    long fact = 1;
    for (i = 1; i <= 12; i++) fact *= i;
    printf("12!=%ld\n", fact);
    return 0;
}

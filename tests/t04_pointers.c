#include <stdio.h>
void swap(int *x, int *y) { int t = *x; *x = *y; *y = t; }
void fill(int *p, int n, int v) { int i; for (i = 0; i < n; i++) *(p + i) = v * i; }
int sum(int *a, int n) { int s = 0; int *end = a + n; while (a < end) s += *a++; return s; }
void minmax(int a[], int n, int *mn, int *mx) {
    *mn = *mx = a[0];
    for (int i = 1; i < n; i++) { if (a[i] < *mn) *mn = a[i]; if (a[i] > *mx) *mx = a[i]; }
}
int main() {
    int a = 3, b = 7;
    swap(&a, &b);
    printf("a=%d b=%d\n", a, b);
    int arr[6];
    fill(arr, 6, 3);
    printf("sum=%d\n", sum(arr, 6));
    int *p = arr;
    p += 2;
    printf("%d %d %d\n", *p, p[1], *(p - 1));
    printf("diff=%d\n", (int)(&arr[5] - p));
    int **pp = &p;
    **pp = 100;
    printf("arr[2]=%d\n", arr[2]);
    int mn, mx;
    minmax(arr, 6, &mn, &mx);
    printf("min=%d max=%d\n", mn, mx);
    int x = 10;
    int *q = &x;
    *q += 5;
    (*q)++;
    printf("x=%d\n", x);
    char str[] = "pointer";
    char *c = str;
    while (*c) { printf("%c", *c - 32); c++; }
    printf("\n");
    int *np = NULL;
    printf("null? %d\n", np == NULL);
    return 0;
}

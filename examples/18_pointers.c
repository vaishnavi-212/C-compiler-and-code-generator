// Pointers: swap by address, pointer arithmetic, pointers to pointers
#include <stdio.h>

void swap(int *x, int *y) {
    int t = *x;
    *x = *y;
    *y = t;
}

int sum(int *a, int n) {
    int s = 0;
    int *end = a + n;
    while (a < end) s += *a++;
    return s;
}

void minmax(int a[], int n, int *min, int *max) {
    *min = *max = a[0];
    for (int i = 1; i < n; i++) {
        if (a[i] < *min) *min = a[i];
        if (a[i] > *max) *max = a[i];
    }
}

int main() {
    int x = 3, y = 7;
    swap(&x, &y);
    printf("x = %d, y = %d\n", x, y);
    int arr[5] = {4, 8, 15, 16, 23};
    int *p = arr + 1;
    printf("*p = %d, p[2] = %d, *(p - 1) = %d\n", *p, p[2], *(p - 1));
    printf("sum = %d, elements between = %d\n", sum(arr, 5), (int)(&arr[4] - p));
    int **pp = &p;
    **pp = 42;
    printf("arr[1] is now %d\n", arr[1]);
    int lo, hi;
    minmax(arr, 5, &lo, &hi);
    printf("min = %d, max = %d\n", lo, hi);
    return 0;
}

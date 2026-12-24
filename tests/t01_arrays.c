#include <stdio.h>
#define N 10
int main(void) {
    int a[N] = {5, 3, 9, 1, 7, 2, 8, 6, 4, 0};
    int i, j, sum = 0, max = a[0];
    for (i = 0; i < N; i++) { sum += a[i]; if (a[i] > max) max = a[i]; }
    printf("sum=%d max=%d avg=%.2f\n", sum, max, (float)sum / N);
    for (i = 0; i < N - 1; i++)
        for (j = 0; j < N - 1 - i; j++)
            if (a[j] > a[j + 1]) { int t = a[j]; a[j] = a[j + 1]; a[j + 1] = t; }
    for (i = 0; i < N; i++) printf("%d ", a[i]);
    printf("\n");
    for (i = 0, j = N - 1; i < j; i++, j--) { int t = a[i]; a[i] = a[j]; a[j] = t; }
    for (i = 0; i < N; i++) printf("%d%c", a[i], i == N - 1 ? '\n' : ',');
    int b[5] = {1, 2};
    printf("%d %d %d %d %d\n", b[0], b[1], b[2], b[3], b[4]);
    int c[] = {10, 20, 30};
    printf("len=%d\n", (int)(sizeof(c) / sizeof(c[0])));
    return 0;
}

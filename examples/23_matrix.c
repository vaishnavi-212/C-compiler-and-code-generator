// 2-D arrays: matrix multiplication and passing matrices to functions
#include <stdio.h>
#define N 3

void multiply(int a[][N], int b[][N], int c[][N]) {
    for (int i = 0; i < N; i++)
        for (int j = 0; j < N; j++) {
            c[i][j] = 0;
            for (int k = 0; k < N; k++) c[i][j] += a[i][k] * b[k][j];
        }
}

void print(int m[][N]) {
    for (int i = 0; i < N; i++) {
        for (int j = 0; j < N; j++) printf("%5d", m[i][j]);
        printf("\n");
    }
}

int main() {
    int a[N][N] = {{1, 2, 3}, {4, 5, 6}, {7, 8, 9}};
    int b[N][N] = {{9, 8, 7}, {6, 5, 4}, {3, 2, 1}};
    int c[N][N];
    multiply(a, b, c);
    print(c);
    int trace = 0;
    for (int i = 0; i < N; i++) trace += c[i][i];
    printf("trace = %d\n", trace);
    return 0;
}

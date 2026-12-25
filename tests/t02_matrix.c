#include <stdio.h>
int main() {
    int a[3][3] = {{1, 2, 3}, {4, 5, 6}, {7, 8, 9}};
    int b[3][3] = {{9, 8, 7}, {6, 5, 4}, {3, 2, 1}};
    int c[3][3];
    int i, j, k;
    for (i = 0; i < 3; i++)
        for (j = 0; j < 3; j++) {
            c[i][j] = 0;
            for (k = 0; k < 3; k++) c[i][j] += a[i][k] * b[k][j];
        }
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) printf("%5d", c[i][j]);
        printf("\n");
    }
    int t[3][3];
    for (i = 0; i < 3; i++) for (j = 0; j < 3; j++) t[j][i] = a[i][j];
    printf("trace=%d t[0][2]=%d\n", t[0][0] + t[1][1] + t[2][2], t[0][2]);
    float m[2][2] = {{1.5, 2.5}, {3.0, 4.0}};
    printf("det=%.2f\n", m[0][0] * m[1][1] - m[0][1] * m[1][0]);
    return 0;
}

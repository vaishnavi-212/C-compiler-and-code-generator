#include <stdio.h>
#define R 3
#define C 4
void readM(int m[][C]) { int i, j; for (i = 0; i < R; i++) for (j = 0; j < C; j++) m[i][j] = i * C + j; }
int sumM(int m[R][C]) { int s = 0, i, j; for (i = 0; i < R; i++) for (j = 0; j < C; j++) s += m[i][j]; return s; }
void rowSums(int m[][C], int out[]) { for (int i = 0; i < R; i++) { out[i] = 0; for (int j = 0; j < C; j++) out[i] += m[i][j]; } }
int main() {
    int m[R][C], rs[R];
    readM(m);
    printf("sum=%d\n", sumM(m));
    rowSums(m, rs);
    printf("%d %d %d\n", rs[0], rs[1], rs[2]);
    int *p = &m[1][0];
    printf("%d %d\n", p[2], *(*(m + 2) + 3));
    return 0;
}

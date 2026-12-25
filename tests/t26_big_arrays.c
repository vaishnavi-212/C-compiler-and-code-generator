#include <stdio.h>
int g[2000];
int main() {
    int a[1000], i;
    long s = 0;
    for (i = 0; i < 1000; i++) a[i] = i * 3 % 7;
    for (i = 0; i < 1000; i++) s += a[i];
    for (i = 0; i < 2000; i++) g[i] = i;
    char text[3000];
    for (i = 0; i < 2999; i++) text[i] = 'a' + i % 26;
    text[2999] = 0;
    printf("s=%ld g=%d last=%c\n", s, g[1999] + g[0], text[2998]);
    int zero[600] = {0};
    int nz = 0;
    for (i = 0; i < 600; i++) nz += zero[i] != 0;
    printf("nz=%d\n", nz);
    return 0;
}

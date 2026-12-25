#include <stdio.h>
int main() {
    printf("%d %d %d\n", (int)sizeof(int), (int)sizeof(char), (int)sizeof(float));
    int arr[7];
    char buf[13];
    printf("%d %d\n", (int)sizeof arr, (int)sizeof(buf));
    float f = 7.9;
    int i = (int)f;
    char c = (char)300;
    printf("%d %d %d\n", i, c, (int)(char)200);
    printf("%.2f\n", (float)7 / 2);
    int x = 'A' + 1;
    printf("%c %d\n", x, x);
    unsigned char uc = 65;
    printf("%c\n", uc);
    short s = 1000;
    long l = 100000;
    printf("%d %ld\n", s, l);
    float g = 1 / 3;
    printf("%.2f\n", g);
    return 0;
}

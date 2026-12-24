#include <stdio.h>
int sum10(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j) { return a + b + c + d + e + f + g + h + i + j; }
float mix(int a, float b, int c, float d) { return a * b + c * d; }
float fsum9(float a, float b, float c, float d, float e, float f, float g, float h, float i) { return a + b + c + d + e + f + g + h + i; }
int main() {
    printf("%d\n", sum10(1, 2, 3, 4, 5, 6, 7, 8, 9, 10));
    printf("%.2f\n", mix(2, 1.5, 3, 0.5));
    printf("%.1f\n", fsum9(1, 2, 3, 4, 5, 6, 7, 8, 9));
    printf("%d %d %d %d %d %d %d %d %d %d\n", 1, 2, 3, 4, 5, 6, 7, 8, 9, 10);
    printf("%d %.1f %d %.1f %c %s\n", 1, 2.5, 3, 4.5, 'x', "end");
    return 0;
}

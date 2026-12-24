#include <stdio.h>
#include <math.h>
float area(float r) { return 3.14159f * r * r; }
int main() {
    float a = 1, b = -3, c = 2;
    float disc = b * b - 4 * a * c;
    float r1 = (-b + sqrt(disc)) / (2 * a), r2 = (-b - sqrt(disc)) / (2 * a);
    printf("roots %.2f %.2f\n", r1, r2);
    printf("%.3f %.1f %.1f %.1f\n", sqrt(2.0), pow(2, 10), fabs(-3.5), floor(2.7));
    printf("%.1f %.4f\n", ceil(2.1), area(2.5));
    double celsius = 37.5;
    printf("F=%.1f\n", celsius * 9 / 5 + 32);
    int i; float sum = 0;
    for (i = 1; i <= 10; i++) sum += 1.0 / i;
    printf("H10=%.4f\n", sum);
    int n = 7;
    float avg = (float)n / 2;
    printf("%.2f %d %d\n", avg, (int)3.99, (int)-3.99);
    printf("%e\n", 12345.678f);
    printf("%g %g\n", 0.0001f, 100000.0f);
    return 0;
}

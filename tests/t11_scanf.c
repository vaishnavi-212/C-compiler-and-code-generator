#include <stdio.h>
int main() {
    int n, i, a[100], sum = 0, mx;
    char name[30];
    float f;
    printf("Enter n: ");
    scanf("%d", &n);
    for (i = 0; i < n; i++) scanf("%d", &a[i]);
    mx = a[0];
    for (i = 0; i < n; i++) { sum += a[i]; if (a[i] > mx) mx = a[i]; }
    printf("\nsum=%d max=%d\n", sum, mx);
    scanf("%s", name);
    scanf("%f", &f);
    printf("hello %s, f*2=%.2f\n", name, f * 2);
    int x, y;
    int r = scanf("%d,%d", &x, &y);
    printf("r=%d x=%d y=%d\n", r, x, y);
    char c;
    scanf(" %c", &c);
    printf("c=%c\n", c);
    r = scanf("%d", &x);
    printf("eof=%d\n", r);
    return 0;
}

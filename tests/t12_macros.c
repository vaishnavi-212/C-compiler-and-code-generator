#include <stdio.h>
#define PI 3.14159
#define SQUARE(x) ((x) * (x))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define SIZE 5
#define DEBUG
#define STR(x) #x
#define CAT(a, b) a##b
int main() {
    int arr[SIZE] = {1, 2, 3, 4, 5};
    int i, CAT(to, tal) = 0;
    for (i = 0; i < SIZE; i++) total += SQUARE(arr[i]);
    printf("total=%d max=%d\n", total, MAX(17, 42));
    printf("area=%.3f\n", PI * SQUARE(2.0));
#ifdef DEBUG
    printf("debug on\n");
#else
    printf("debug off\n");
#endif
#if SIZE > 3 && defined(DEBUG)
    printf("big size\n");
#endif
#ifndef RELEASE
    printf("%s\n", STR(hello world));
#endif
#undef SIZE
#ifdef SIZE
    printf("still defined\n");
#endif
    printf("%d\n", SQUARE(1 + 2));
    return 0;
}

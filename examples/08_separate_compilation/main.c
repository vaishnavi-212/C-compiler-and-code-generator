// Separate compilation: this file and mathlib.c are compiled and assembled
// on their own; the linker joins main.o, mathlib.o, crt0.o and libc.a.
int square(int x);            // defined in mathlib.c
int power(int b, int e);      // defined in mathlib.c
float average(int a, int b);  // defined in mathlib.c
int abs(int x);               // from the C library (libc.a)

int total = 0;                // a global: the linker gives it an address in .data

int main() {
    int i;
    for (i = 1; i <= 5; i++) {
        total = total + square(i);
        printf("%d squared = %d\n", i, square(i));
    }
    printf("sum of squares = %d\n", total);
    printf("2^10 = %d, |3 - 10| = %d\n", power(2, 10), abs(3 - 10));
    printf("average of 7 and 8 = %.1f\n", average(7, 8));
    return 0;
}

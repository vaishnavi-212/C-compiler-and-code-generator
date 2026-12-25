// mathlib.c - a second module. It has no main(): its functions are
// exported (.globl) and the linker connects the calls in main.c to them.
int calls = 0;                // global of this file

int square(int x) {
    calls++;
    return x * x;
}

int power(int b, int e) {
    int r = 1;
    while (e > 0) {
        r = r * b;
        e--;
    }
    return r;
}

float average(int a, int b) {
    return (a + b) / 2.0;
}

#include <stdio.h>
int main() {
    int c, lines = 0, chars = 0, digits = 0;
    while ((c = getchar()) != EOF) {
        chars++;
        if (c == '\n') lines++;
        if (c >= '0' && c <= '9') digits++;
        if (c >= 'a' && c <= 'z') putchar(c - 32); else putchar(c);
    }
    printf("lines=%d chars=%d digits=%d\n", lines, chars, digits);
    return 0;
}

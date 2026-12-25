#include <stdio.h>
int main() {
    printf("%d %d %d %d\n", 0x1F, 0XFF, 017, 10u);
    printf("%.2f %.2f %.1f\n", 1.5e2, .25, 3.f);
    printf("[\t] [\\] [\"] [\'] %c%c\n", '\x41', '\102');
    printf("%d %d\n", '\n', '\0');
    printf("concat" "enated " "strings\n");
    printf("%5d|%-5d|%05d\n", 42, 42, 42);
    printf("%8.3f|%-8.2f|\n", 3.14159, 2.5);
    printf("%10s|%-10s|\n", "right", "left");
    printf("100%%\n");
    return 0;
}

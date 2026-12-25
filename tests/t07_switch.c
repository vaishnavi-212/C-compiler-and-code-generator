#include <stdio.h>
int calc(int a, char op, int b) {
    switch (op) {
        case '+': return a + b;
        case '-': return a - b;
        case '*': return a * b;
        case '/': if (b == 0) return 0; return a / b;
        case '%': return a % b;
        default: return -1;
    }
}
const char *day(int d) {
    switch (d) { case 0: return "Sun"; case 6: return "Sat"; default: return "Weekday"; }
}
int main() {
    printf("%d %d %d %d %d %d\n", calc(7, '+', 3), calc(7, '-', 3), calc(7, '*', 3), calc(7, '/', 3), calc(7, '%', 3), calc(7, '?', 3));
    int i;
    for (i = 0; i < 6; i++) {
        switch (i) {
            case 0: printf("zero "); 
            case 1: printf("one "); break;
            case 2: case 3: printf("two-or-three "); break;
            default: printf("big ");
        }
    }
    printf("\n%s %s %s\n", day(0), day(3), day(6));
    int grade = 85;
    switch (grade / 10) { case 10: case 9: printf("A\n"); break; case 8: printf("B\n"); break; default: printf("C\n"); }
    return 0;
}

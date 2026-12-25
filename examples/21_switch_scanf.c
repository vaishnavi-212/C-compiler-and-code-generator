// Input with scanf, a switch-based calculator, do-while and break
#include <stdio.h>

int main() {
    int n;
    printf("How many operations? ");
    scanf("%d", &n);
    printf("%d\n", n);
    int done = 0;
    do {
        int a, b;
        char op;
        if (scanf("%d %c %d", &a, &op, &b) != 3) break;
        switch (op) {
            case '+': printf("%d + %d = %d\n", a, b, a + b); break;
            case '-': printf("%d - %d = %d\n", a, b, a - b); break;
            case '*': printf("%d * %d = %d\n", a, b, a * b); break;
            case '/':
                if (b == 0) { printf("cannot divide by zero\n"); break; }
                printf("%d / %d = %d remainder %d\n", a, b, a / b, a % b);
                break;
            default: printf("unknown operator '%c'\n", op);
        }
        done++;
    } while (done < n);
    float x;
    scanf("%f", &x);
    printf("%.2f squared is %.2f\n", x, x * x);
    return 0;
}

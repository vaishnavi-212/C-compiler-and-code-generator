#include <stdio.h>
int counter(void) { static int count = 0; count++; return count; }
int primes[10] = {2, 3, 5, 7, 11};
float rates[3] = {1.5, 2.25};
char title[] = "Report";
const char *msg = "global pointer";
int total;
static int hidden = 9;
void addTotal(int v) { total += v; }
int main() {
    counter(); counter();
    printf("counter=%d\n", counter());
    int i, s = 0;
    for (i = 0; i < 10; i++) s += primes[i];
    printf("s=%d %.2f %.2f %.2f\n", s, rates[0], rates[1], rates[2]);
    printf("%s %s %d\n", title, msg, hidden);
    for (i = 1; i <= 4; i++) addTotal(i);
    printf("total=%d\n", total);
    title[0] = 'r';
    printf("%s\n", title);
    return 0;
}

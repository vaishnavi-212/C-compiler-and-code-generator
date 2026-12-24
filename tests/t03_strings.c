#include <stdio.h>
#include <string.h>
int isPal(char s[]) {
    int i = 0, j = strlen(s) - 1;
    while (i < j) { if (s[i] != s[j]) return 0; i++; j--; }
    return 1;
}
void rev(char *s) {
    int n = strlen(s), i;
    for (i = 0; i < n / 2; i++) { char t = s[i]; s[i] = s[n - 1 - i]; s[n - 1 - i] = t; }
}
int main() {
    char a[50] = "Hello", b[50];
    strcpy(b, " World");
    strcat(a, b);
    printf("%s (%d)\n", a, strlen(a));
    printf("cmp=%d %d %d\n", strcmp("abc", "abd") < 0, strcmp("b", "a") > 0, strcmp("x", "x"));
    rev(a);
    printf("%s\n", a);
    printf("%d %d\n", isPal("racecar"), isPal("hello"));
    char s[] = "Programming in C";
    int v = 0, i;
    for (i = 0; s[i] != '\0'; i++) {
        char c = s[i];
        if (c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u') v++;
    }
    printf("vowels=%d\n", v);
    printf("%c%c%c\n", s[0], s[3], s[15]);
    puts("puts works");
    return 0;
}

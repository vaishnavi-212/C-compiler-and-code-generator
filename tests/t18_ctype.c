#include <stdio.h>
#include <ctype.h>
#include <string.h>
void caesar(char *s, int k) {
    for (; *s; s++) {
        if (isupper(*s)) *s = (*s - 'A' + k) % 26 + 'A';
        else if (islower(*s)) *s = (*s - 'a' + k) % 26 + 'a';
    }
}
int main() {
    char text[] = "Hello World 2026, from C!";
    int letters = 0, digits = 0, spaces = 0, words = 0, inWord = 0, i;
    for (i = 0; text[i]; i++) {
        if (isalpha(text[i])) letters++;
        if (isdigit(text[i])) digits++;
        if (isspace(text[i])) { spaces++; inWord = 0; } else if (!inWord) { inWord = 1; words++; }
    }
    printf("letters=%d digits=%d spaces=%d words=%d\n", letters, digits, spaces, words);
    char up[40];
    for (i = 0; text[i]; i++) up[i] = toupper(text[i]);
    up[i] = '\0';
    printf("%s\n", up);
    caesar(text, 3);
    printf("%s\n", text);
    caesar(text, 23);
    printf("%s %d\n", text, isalnum('_'));
    return 0;
}

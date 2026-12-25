// Strings: char arrays, string.h, palindromes, counting words, Caesar cipher
#include <stdio.h>
#include <string.h>
#include <ctype.h>

int isPalindrome(char s[]) {
    int i = 0, j = strlen(s) - 1;
    while (i < j) {
        if (s[i] != s[j]) return 0;
        i++; j--;
    }
    return 1;
}

void reverse(char *s) {
    int n = strlen(s);
    for (int i = 0; i < n / 2; i++) { char t = s[i]; s[i] = s[n - 1 - i]; s[n - 1 - i] = t; }
}

void caesar(char *s, int k) {
    for (; *s; s++) {
        if (isupper(*s)) *s = (*s - 'A' + k) % 26 + 'A';
        else if (islower(*s)) *s = (*s - 'a' + k) % 26 + 'a';
    }
}

int main() {
    char a[40] = "Compiler", b[20];
    strcpy(b, " Design");
    strcat(a, b);
    printf("%s has %d characters\n", a, strlen(a));
    reverse(a);
    printf("reversed: %s\n", a);
    printf("racecar: %d, hello: %d\n", isPalindrome("racecar"), isPalindrome("hello"));
    char text[] = "the quick brown fox jumps";
    int words = 0, in = 0;
    for (int i = 0; text[i] != '\0'; i++) {
        if (isspace(text[i])) in = 0;
        else if (!in) { in = 1; words++; }
    }
    printf("%d words\n", words);
    caesar(text, 3);
    printf("encrypted: %s\n", text);
    printf("strcmp: %d\n", strcmp("apple", "banana") < 0);
    return 0;
}

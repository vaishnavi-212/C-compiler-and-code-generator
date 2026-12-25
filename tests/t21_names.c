#include <stdio.h>
#include <string.h>
int main() {
    char names[5][20] = {"Zara", "Arun", "Meera", "Bala", "Kiran"};
    char tmp[20];
    int i, j;
    for (i = 0; i < 5; i++)
        for (j = i + 1; j < 5; j++)
            if (strcmp(names[i], names[j]) > 0) { strcpy(tmp, names[i]); strcpy(names[i], names[j]); strcpy(names[j], tmp); }
    for (i = 0; i < 5; i++) printf("%d. %s\n", i + 1, names[i]);
    char *days[] = {"Mon", "Tue", "Wed"};
    for (i = 0; i < 3; i++) printf("%s%s", days[i], i < 2 ? "," : "\n");
    printf("%c %d\n", days[1][1], (int)strlen(names[2]));
    return 0;
}

// Structs and typedef: an array of records, pointers to structs, nested structs
#include <stdio.h>
#include <string.h>

typedef struct {
    char name[16];
    int roll;
    float marks[3];
} Student;

struct Point { int x, y; };
struct Rect { struct Point tl, br; };

float average(Student *s) { return (s->marks[0] + s->marks[1] + s->marks[2]) / 3; }
int area(struct Rect *r) { return (r->br.x - r->tl.x) * (r->br.y - r->tl.y); }

int main() {
    Student s[3] = {
        {"Asha", 1, {90, 85.5, 70}},
        {"Ravi", 2, {60, 75, 80}},
        {"Meena", 3, {99, 98, 97}},
    };
    int best = 0;
    for (int i = 0; i < 3; i++) {
        printf("%-6s roll %d  average %.2f\n", s[i].name, s[i].roll, average(&s[i]));
        if (average(&s[i]) > average(&s[best])) best = i;
    }
    printf("topper: %s\n", s[best].name);
    struct Rect r = {{1, 1}, {6, 5}};
    struct Point p = r.br;
    p.x += 10;
    printf("area = %d, p = (%d, %d), sizeof(Student) = %d\n", area(&r), p.x, p.y, (int)sizeof(Student));
    return 0;
}

#include <stdio.h>
#include <string.h>
struct Point { int x, y; };
typedef struct {
    char name[20];
    int roll;
    float marks[3];
} Student;
struct Rect { struct Point tl, br; };
float avg(Student *s) { return (s->marks[0] + s->marks[1] + s->marks[2]) / 3; }
int area(struct Rect *r) { return (r->br.x - r->tl.x) * (r->br.y - r->tl.y); }
void move(struct Point *p, int dx, int dy) { p->x += dx; p->y += dy; }
int main() {
    Student s[3];
    strcpy(s[0].name, "Asha"); s[0].roll = 1; s[0].marks[0] = 90; s[0].marks[1] = 85.5; s[0].marks[2] = 70;
    strcpy(s[1].name, "Ravi"); s[1].roll = 2; s[1].marks[0] = 60; s[1].marks[1] = 75; s[1].marks[2] = 80;
    strcpy(s[2].name, "Meena"); s[2].roll = 3; s[2].marks[0] = 99; s[2].marks[1] = 98; s[2].marks[2] = 97;
    int i, best = 0;
    for (i = 0; i < 3; i++) {
        printf("%-6s %d %.2f\n", s[i].name, s[i].roll, avg(&s[i]));
        if (avg(&s[i]) > avg(&s[best])) best = i;
    }
    printf("topper: %s\n", s[best].name);
    struct Point p = {3, 4}, q;
    q = p;
    move(&q, 10, 20);
    printf("p=(%d,%d) q=(%d,%d)\n", p.x, p.y, q.x, q.y);
    struct Rect r = {{0, 0}, {5, 4}};
    printf("area=%d size=%d\n", area(&r), (int)sizeof(struct Rect));
    Student t = s[1];
    t.roll = 42;
    printf("%s %d %d\n", t.name, t.roll, s[1].roll);
    printf("sizeof Student=%d\n", (int)sizeof(Student));
    return 0;
}

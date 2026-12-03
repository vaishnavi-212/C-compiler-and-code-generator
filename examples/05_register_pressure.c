// Many values alive at once: try fewer registers (K) to see spills
int main() {
    int a = 1; int b = 2; int c = 3; int d = 4;
    int e = 5; int f = 6; int g = 7; int h = 8;
    int i;
    for (i = 0; i < 3; i++) {
        a = a + b; b = b + c; c = c + d; d = d + e;
        e = e + f; f = f + g; g = g + h; h = h + a;
    }
    printf("%d %d %d %d %d %d %d %d\n", a, b, c, d, e, f, g, h);
    return 0;
}

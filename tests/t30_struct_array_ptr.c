#include <stdio.h>
#include <string.h>
struct Item { char name[16]; int qty; float price; };
float total(struct Item *items, int n) { float t = 0; for (int i = 0; i < n; i++) t += items[i].qty * items[i].price; return t; }
void restock(struct Item *it, int extra) { it->qty += extra; }
struct Item *cheapest(struct Item items[], int n) {
    struct Item *best = &items[0];
    for (int i = 1; i < n; i++) if (items[i].price < best->price) best = items + i;
    return best;
}
int main() {
    struct Item shop[3] = {{"pen", 10, 5.5}, {"book", 2, 120.0}, {"eraser", 5, 3.25}};
    printf("total=%.2f\n", total(shop, 3));
    restock(&shop[1], 3);
    struct Item *c = cheapest(shop, 3);
    printf("%s %d %.2f\n", c->name, shop[1].qty, (*c).price);
    struct Item *p = shop;
    p++;
    printf("%s %c\n", p->name, p->name[0]);
    strcpy((p + 1)->name, "sharpener");
    printf("%s\n", shop[2].name);
    return 0;
}

#include <stdio.h>
void printA(int a[], int n) { for (int i = 0; i < n; i++) printf("%d ", a[i]); printf("\n"); }
void selection(int a[], int n) {
    for (int i = 0; i < n - 1; i++) { int m = i; for (int j = i + 1; j < n; j++) if (a[j] < a[m]) m = j; int t = a[i]; a[i] = a[m]; a[m] = t; }
}
void insertion(int a[], int n) {
    for (int i = 1; i < n; i++) { int key = a[i], j = i - 1; while (j >= 0 && a[j] > key) { a[j + 1] = a[j]; j--; } a[j + 1] = key; }
}
int partition(int a[], int lo, int hi) {
    int p = a[hi], i = lo - 1;
    for (int j = lo; j < hi; j++) if (a[j] <= p) { i++; int t = a[i]; a[i] = a[j]; a[j] = t; }
    int t = a[i + 1]; a[i + 1] = a[hi]; a[hi] = t;
    return i + 1;
}
void quick(int a[], int lo, int hi) { if (lo < hi) { int p = partition(a, lo, hi); quick(a, lo, p - 1); quick(a, p + 1, hi); } }
void merge(int a[], int l, int m, int r) {
    int tmp[50], i = l, j = m + 1, k = 0;
    while (i <= m && j <= r) tmp[k++] = a[i] <= a[j] ? a[i++] : a[j++];
    while (i <= m) tmp[k++] = a[i++];
    while (j <= r) tmp[k++] = a[j++];
    for (i = 0; i < k; i++) a[l + i] = tmp[i];
}
void msort(int a[], int l, int r) { if (l < r) { int m = (l + r) / 2; msort(a, l, m); msort(a, m + 1, r); merge(a, l, m, r); } }
int main() {
    int a[] = {29, 10, 14, 37, 13, 5, 88, 1}, b[8], c[8], d[8];
    int n = 8;
    for (int i = 0; i < n; i++) b[i] = c[i] = d[i] = a[i];
    selection(a, n); printA(a, n);
    insertion(b, n); printA(b, n);
    quick(c, 0, n - 1); printA(c, n);
    msort(d, 0, n - 1); printA(d, n);
    return 0;
}

#include <stdio.h>
#include <stdlib.h>
typedef struct Node { int key; struct Node *left, *right; } Node;
Node *insert(Node *r, int k) {
    if (!r) { r = (Node *)malloc(sizeof(Node)); r->key = k; r->left = r->right = NULL; return r; }
    if (k < r->key) r->left = insert(r->left, k); else r->right = insert(r->right, k);
    return r;
}
void inorder(Node *r) { if (r) { inorder(r->left); printf("%d ", r->key); inorder(r->right); } }
int height(Node *r) { if (!r) return 0; int a = height(r->left), b = height(r->right); return 1 + (a > b ? a : b); }
int count(Node *r) { return r ? 1 + count(r->left) + count(r->right) : 0; }
Node *find(Node *r, int k) { while (r && r->key != k) r = k < r->key ? r->left : r->right; return r; }
int main() {
    int keys[] = {50, 30, 70, 20, 40, 60, 80, 35, 45, 65};
    Node *root = NULL;
    for (int i = 0; i < 10; i++) root = insert(root, keys[i]);
    inorder(root);
    printf("\nheight=%d count=%d\n", height(root), count(root));
    printf("found 45: %d, found 99: %d\n", find(root, 45) != NULL, find(root, 99) != NULL);
    return 0;
}

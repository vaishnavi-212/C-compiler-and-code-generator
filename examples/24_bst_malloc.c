// A binary search tree: struct pointers, recursion and malloc
#include <stdio.h>
#include <stdlib.h>

typedef struct Node {
    int key;
    struct Node *left, *right;
} Node;

Node *insert(Node *r, int k) {
    if (!r) {
        r = (Node *)malloc(sizeof(Node));
        r->key = k;
        r->left = r->right = NULL;
        return r;
    }
    if (k < r->key) r->left = insert(r->left, k);
    else r->right = insert(r->right, k);
    return r;
}

void inorder(Node *r) {
    if (r) { inorder(r->left); printf("%d ", r->key); inorder(r->right); }
}

int height(Node *r) {
    if (!r) return 0;
    int a = height(r->left), b = height(r->right);
    return 1 + (a > b ? a : b);
}

int main() {
    int keys[] = {50, 30, 70, 20, 40, 60, 80, 35};
    Node *root = NULL;
    for (int i = 0; i < 8; i++) root = insert(root, keys[i]);
    inorder(root);
    printf("\nheight = %d\n", height(root));
    return 0;
}

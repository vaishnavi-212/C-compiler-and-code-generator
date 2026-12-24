// Link errors: every file compiles without errors, but the program
// cannot be linked. Compare the compiler's notes with the linker's errors.
int helper(int x);            // declared, but no file defines it
int counter;                  // defined here ...

int main() {
    counter = helper(2);
    printf("%d\n", counter);
    return 0;
}

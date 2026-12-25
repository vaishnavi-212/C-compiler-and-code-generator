// util.c - defines counter a second time: "multiple definition"
int counter = 5;

int helpr(int x) {            // a typo: helpr instead of helper
    return x * 2;
}

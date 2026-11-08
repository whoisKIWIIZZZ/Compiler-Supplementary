int step(int acc, int index) {
    int a = acc * 3 + index;
    int b = a * 5 + 7;
    int c = a + b - index;
    int d = b * 2 - a;
    return c * 2 + d;
}

int strength_loop(int limit, int input_seed, int input_state) {
    int acc = input_state;
    int i = 0;
    while (i < limit) {
        int value = step(acc - 32760, (i + input_seed) % 1024 - 512);
        int q = value / 7;
        int r = value % 32;
        acc = (q + r) % 65521;
        if (acc < 0) {
            acc = acc + 65521;
        }
        i = i + 1;
    }
    return acc * 1024 + i % 1024;
}

int main() {
    int limit = getint();
    int input_seed = getint();
    int input_state = getint();
    if (limit < 1 || limit > 30000000 || input_seed < 0 || input_seed > 1023 || input_state < 0 || input_state > 65520) {
        putint(-1);
        return 1;
    }
    int result = strength_loop(limit, input_seed, input_state);
    putint(result);
    return result % 256;
}

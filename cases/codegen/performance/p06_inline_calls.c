int adjust(int a, int b) {
    int x = a * 3 + b;
    int y = a + b * 2;
    return (x + y) / 8 + (x - y) * 2;
}

int blend(int x, int y) {
    int r = adjust(x, y);
    return adjust(r % 1024, y) + r;
}

int call_loop(int limit, int input_seed, int input_state) {
    int x = input_seed;
    int state = input_state;
    int i = 0;
    while (i < limit) {
        x = (x * 37 + 11) % 2048;
        state = (state + blend(x, state % 1024)) % 32768;
        if (state < 0) {
            state = state + 32768;
        }
        i = i + 1;
    }
    return state * 2048 + x;
}

int main() {
    int limit = getint();
    int input_seed = getint();
    int input_state = getint();
    if (limit < 1 || limit > 60000000 || input_seed < 0 || input_seed > 2047 || input_state < 0 || input_state > 32767) {
        putint(-1);
        return 1;
    }
    int result = call_loop(limit, input_seed, input_state);
    putint(result);
    return result % 256;
}

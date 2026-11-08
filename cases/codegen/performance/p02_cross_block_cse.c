int common_expr(int limit, int input_seed, int input_state) {
    int x = input_seed;
    int y = (input_seed * 3 + 17) % 8192;
    int state = input_state;
    int i = 0;
    while (i < limit) {
        x = (x * 37 + 19) % 8192;
        y = (y * 53 + 29) % 8192;
        int a = (x * y + x + y) / (y % 31 + 1);
        int b = 0;
        if ((x / 128) % 2 == 0) {
            b = (x * y + x + y) / (y % 31 + 1) + x;
        } else {
            b = (x * y + x + y) / (y % 31 + 1) - y;
        }
        state = (state + a + b) % 65536;
        if (state < 0) {
            state = state + 65536;
        }
        i = i + 1;
    }
    return state * 8192 + x;
}

int main() {
    int limit = getint();
    int input_seed = getint();
    int input_state = getint();
    if (limit < 1 || limit > 60000000 || input_seed < 0 || input_seed > 8191 || input_state < 0 || input_state > 65535) {
        putint(-1);
        return 1;
    }
    int result = common_expr(limit, input_seed, input_state);
    putint(result);
    return result % 256;
}

int guarded_update(int x, int d, int state) {
    if (d != 0 && x / d > 800) {
        if (d != 0 && x / d > 800) {
            return (state * 3 + x + x / d + 7) % 8192;
        }
    } else if (d < 0 && x % 5 == 0) {
        if (d < 0) {
            return (state * 7 + x + 13) % 8192;
        }
    }
    return (state * 5 + x + 11) % 8192;
}

int branch_loop(int limit, int input_seed, int input_state) {
    int x = input_seed;
    int state = input_state;
    int i = 0;
    while (i < limit) {
        x = (x * 109 + 37) % 16384;
        int d = x % 17 - 8;
        state = guarded_update(x, d, state);
        i = i + 1;
    }
    return state * 16384 + x;
}

int main() {
    int limit = getint();
    int input_seed = getint();
    int input_state = getint();
    if (limit < 1 || limit > 24000000 || input_seed < 0 || input_seed > 16383 || input_state < 0 || input_state > 8191) {
        putint(-1);
        return 1;
    }
    int result = branch_loop(limit, input_seed, input_state);
    putint(result);
    return result % 256;
}

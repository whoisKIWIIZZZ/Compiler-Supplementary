int run_mode(int state, int mode) {
    int i = 0;
    while (i < 1000000) {
        if (mode == 0) {
            state = (state * 3 + i % 1024 + 7) % 4096;
        } else {
            state = (state * 5 + i % 1009 + 13) % 4096;
        }
        if (mode == 0) {
            state = (state * 7 + i % 512 + 19) % 4096;
        } else {
            state = (state * 3 + i % 509 + 23) % 4096;
        }
        if (mode == 0) {
            state = (state * 5 + i % 256 + 29) % 4096;
        } else {
            state = (state * 7 + i % 251 + 31) % 4096;
        }
        if (mode == 0) {
            state = (state * 3 + i % 128 + 37) % 4096;
        } else {
            state = (state * 5 + i % 127 + 41) % 4096;
        }
        i = i + 1;
    }
    return state;
}

int unswitch_loop(int limit, int input_seed, int input_state) {
    int state = input_state;
    int seed = input_seed;
    int block = 0;
    while (block < limit) {
        seed = (seed * 37 + state + 17) % 8192;
        state = run_mode(state, (seed / 32) % 2);
        block = block + 1;
    }
    return state * 8192 + seed;
}

int main() {
    int limit = getint();
    int input_seed = getint();
    int input_state = getint();
    if (limit < 1 || limit > 48 || input_seed < 0 || input_seed > 8191 || input_state < 0 || input_state > 4095) {
        putint(-1);
        return 1;
    }
    int result = unswitch_loop(limit, input_seed, input_state);
    putint(result);
    return result % 256;
}

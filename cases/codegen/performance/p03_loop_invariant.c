int stable(int seed) {
    int a = seed * seed + seed * 31 + 17;
    int b = a / 13;
    return b % 1009;
}

int invariant_loop(int limit, int input_seed, int input_state) {
    int seed = input_seed;
    int state = input_state;
    int block = 0;
    while (block < limit) {
        seed = (seed * 109 + state + 37) % 4096;
        int i = 0;
        while (i < 4093) {
            int invariant = stable(seed);
            state = (state * 3 + invariant + i) % 8192;
            i = i + 1;
        }
        block = block + 1;
    }
    return state * 4096 + seed;
}

int main() {
    int limit = getint();
    int input_seed = getint();
    int input_state = getint();
    if (limit < 1 || limit > 32000 || input_seed < 0 || input_seed > 4095 || input_state < 0 || input_state > 8191) {
        putint(-1);
        return 1;
    }
    int result = invariant_loop(limit, input_seed, input_state);
    putint(result);
    return result % 256;
}

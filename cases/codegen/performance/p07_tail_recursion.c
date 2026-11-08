int walk(int n, int state, int slope) {
    if (n <= 0) {
        return state;
    }
    int next = (state * 5 + n + slope) % 8192;
    return walk(n - 1, next, slope);
}

int recursive_loop(int limit, int input_seed, int input_state) {
    int state = input_state;
    int seed = input_seed;
    int block = 0;
    while (block < limit) {
        seed = (seed * 37 + state + 17) % 4096;
        state = walk(192 + seed % 97, state, seed);
        block = block + 1;
    }
    return state * 4096 + seed;
}

int main() {
    int limit = getint();
    int input_seed = getint();
    int input_state = getint();
    if (limit < 1 || limit > 600000 || input_seed < 0 || input_seed > 4095 || input_state < 0 || input_state > 8191) {
        putint(-1);
        return 1;
    }
    int result = recursive_loop(limit, input_seed, input_state);
    putint(result);
    return result % 256;
}

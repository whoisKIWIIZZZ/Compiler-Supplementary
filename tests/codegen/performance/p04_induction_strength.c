int induction_loop(int limit, int input_seed, int input_state) {
    int state = input_state;
    int block = 0;
    while (block < limit) {
        int i = 0;
        while (i < 10000000) {
            int u = i * 17 + block * 13 + input_seed + 19;
            int v = i * 23 + block * 7 + 29;
            int w = i * 7 + block * 3 + 11;
            state = (state * 5 + u + v - w) % 4096;
            i = i + 1;
        }
        block = block + 1;
    }
    return state * 1024 + block;
}

int main() {
    int limit = getint();
    int input_seed = getint();
    int input_state = getint();
    if (limit < 1 || limit > 12 || input_seed < 0 || input_seed > 4095 || input_state < 0 || input_state > 4095) {
        putint(-1);
        return 1;
    }
    int result = induction_loop(limit, input_seed, input_state);
    putint(result);
    return result % 256;
}

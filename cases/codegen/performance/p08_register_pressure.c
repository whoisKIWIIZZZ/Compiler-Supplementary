int pressure(int limit, int input_seed, int input_state) {
    int a0 = (input_seed + 17) % 4096;
    int a1 = (input_seed + 40) % 4096;
    int a2 = (input_seed + 63) % 4096;
    int a3 = (input_seed + 86) % 4096;
    int a4 = (input_seed + 109) % 4096;
    int a5 = (input_seed + 132) % 4096;
    int a6 = (input_seed + 155) % 4096;
    int a7 = (input_seed + 178) % 4096;
    int a8 = (input_seed + 201) % 4096;
    int a9 = (input_seed + 224) % 4096;
    int a10 = (input_seed + 247) % 4096;
    int a11 = (input_seed + 270) % 4096;
    int a12 = (input_seed + 293) % 4096;
    int a13 = (input_seed + 316) % 4096;
    int a14 = (input_seed + 339) % 4096;
    int a15 = (input_seed + 362) % 4096;
    int trace = input_state;
    int i = 0;
    while (i < limit) {
        int slice = i % 1024;
        int t0 = (a0 * 3 + a5 + slice + 7) % 4096;
        int t1 = (a1 * 5 + a6 + slice + 18) % 4096;
        int t2 = (a2 * 7 + a7 + slice + 29) % 4096;
        int t3 = (a3 * 9 + a8 + slice + 40) % 4096;
        int t4 = (a4 * 11 + a9 + slice + 51) % 4096;
        int t5 = (a5 * 13 + a10 + slice + 62) % 4096;
        int t6 = (a6 * 15 + a11 + slice + 73) % 4096;
        int t7 = (a7 * 17 + a12 + slice + 84) % 4096;
        int t8 = (a8 * 3 + a13 + slice + 95) % 4096;
        int t9 = (a9 * 5 + a14 + slice + 106) % 4096;
        int t10 = (a10 * 7 + a15 + slice + 117) % 4096;
        int t11 = (a11 * 9 + a0 + slice + 128) % 4096;
        int t12 = (a12 * 11 + a1 + slice + 139) % 4096;
        int t13 = (a13 * 13 + a2 + slice + 150) % 4096;
        int t14 = (a14 * 15 + a3 + slice + 161) % 4096;
        int t15 = (a15 * 17 + a4 + slice + 172) % 4096;
        // All old values remain live while the 16 new values are computed.
        int oldmix = a0 * 1 + a1 * 2 + a2 * 3 + a3 * 4 + a4 * 5 + a5 * 6 + a6 * 7 + a7 * 8 + a8 * 9 + a9 * 10 + a10 * 11 + a11 * 12 + a12 * 13 + a13 * 14 + a14 * 15 + a15 * 16;
        trace = (trace * 3 + oldmix) % 65536;
        a0 = t0;
        a1 = t1;
        a2 = t2;
        a3 = t3;
        a4 = t4;
        a5 = t5;
        a6 = t6;
        a7 = t7;
        a8 = t8;
        a9 = t9;
        a10 = t10;
        a11 = t11;
        a12 = t12;
        a13 = t13;
        a14 = t14;
        a15 = t15;
        i = i + 1;
    }
    return trace * 8192 + a0;
}

int main() {
    int limit = getint();
    int input_seed = getint();
    int input_state = getint();
    if (limit < 1 || limit > 12000000 || input_seed < 0 || input_seed > 4095 || input_state < 0 || input_state > 65535) {
        putint(-1);
        return 1;
    }
    int result = pressure(limit, input_seed, input_state);
    putint(result);
    return result % 256;
}

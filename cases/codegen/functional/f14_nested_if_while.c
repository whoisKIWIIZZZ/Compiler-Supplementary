int toyc_entry()
{
    int x = 0;
    while (x < 5) {
        if (x % 2 == 0) {
            x = x + 2;
        } else {
            x = x + 1;
        }
    }
    return x;
}

int main()
{
    int result = toyc_entry();
    putint(result);
    return result;
}

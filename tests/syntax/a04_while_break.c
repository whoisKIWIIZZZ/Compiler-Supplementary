int toyc_entry()
{
    int x = 0;
    while (x < 10) {
        if (x == 0) {
            break;
        }
        x = x + 1;
    }
    return x;
}

int main()
{
    int result = toyc_entry();
    putint(result);
    return result;
}

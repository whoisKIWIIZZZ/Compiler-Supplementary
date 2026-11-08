int toyc_entry()
{
    int x = 3;
    if (x > 2) {
        x = x + 1;
    } else {
        x = x - 1;
    }
    return x;
}

int main()
{
    int result = toyc_entry();
    putint(result);
    return result;
}

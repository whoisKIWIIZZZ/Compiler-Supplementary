int toyc_entry()
{
    int x = 5;
    if (x > 1) {
        return 42;
    }
    return 106;
}

int main()
{
    int result = toyc_entry();
    putint(result);
    return result;
}

int toyc_entry()
{
    int x = 11;
    x = x + 2;
    return x;
}

int main()
{
    int result = toyc_entry();
    putint(result);
    return result;
}

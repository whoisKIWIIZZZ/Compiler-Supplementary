int toyc_entry()
{
    int a = 10;
    int b = 1;
    return a / b; // 10.0
}

int main()
{
    int result = toyc_entry();
    putint(result);
    return result;
}

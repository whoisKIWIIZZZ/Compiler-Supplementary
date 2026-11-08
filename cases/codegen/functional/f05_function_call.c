int add(int a, int b) {
    return a + b;
}

int toyc_entry()
{
    int x = add(11, 2);
    return x;
}

int main()
{
    int result = toyc_entry();
    putint(result);
    return result;
}

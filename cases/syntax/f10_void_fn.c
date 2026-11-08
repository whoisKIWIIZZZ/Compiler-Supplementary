void print() {
    int x = 1;
    x = x + 1;
    ;
}

int toyc_entry()
{
    print();
    return 91;
}

int main()
{
    int result = toyc_entry();
    putint(result);
    return result;
}

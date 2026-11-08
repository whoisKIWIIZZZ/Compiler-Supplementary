int toyc_entry()
{
    int value = getint();
    putint(value * 2);
    return value;
}

int main()
{
    return toyc_entry();
}

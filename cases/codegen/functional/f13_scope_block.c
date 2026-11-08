int toyc_entry()
{
    int x = 91;
    int y = 0;
    {
        int y = 315;
        x = x + y;
    }
    return y;
}

int main()
{
    int result = toyc_entry();
    putint(result);
    return result;
}

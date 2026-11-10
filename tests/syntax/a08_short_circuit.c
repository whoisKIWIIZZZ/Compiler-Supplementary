int toyc_entry()
{
    int a = 0;
    int b = 1;
    if (a && (b / a)) {
        return 0;
    } else if (b || (b / a)) {
        return 13;
    } else {
        return 1;
    }
}

int main()
{
    int result = toyc_entry();
    putint(result);
    return result;
}

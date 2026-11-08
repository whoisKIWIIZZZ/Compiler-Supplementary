int f() {
  return 0;;
}

int toyc_entry()
{
  int f = 5;
  return f;
}

int main()
{
    int result = toyc_entry();
    putint(result);
    return result;
}

int f(int n) {
 if (n) return f(n-1);
 return 0;
}
int main() {
 int x = 1;
 { int x = 2; putint(x); }
 return f(x);
}

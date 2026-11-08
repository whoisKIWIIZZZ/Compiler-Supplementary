// Test: Decl as Stmt — variable/const declarations interspersed with
// regular statements in a single block. The ToyC grammar has:
// Block -> "{" Stmt* "}"  where Stmt -> Decl, so declarations and
// statements can appear in any order (C99+ compatible case).

int toyc_entry()
{
    int result = 0;

    // ordinary assignment before any declaration in this block
    result = result + 2;

    int a = 1;     // declaration after statement

    a = a + 5;     // statement after declaration

    int b = a + 1; // declaration after statement again

    result = result + b;

    const int C = 2; // const decl after statements

    result = result + C;

    int c = b + C;                      // variable after const

    result = result + c;

    return result % 256;
}

int main()
{
    int result = toyc_entry();
    putint(result);
    return result;
}

#include "headers/parser.h"
#include "headers/todo.h"
#include <random>
#include <ctime>
using namespace std;

CompUnit* parse(const vector<Token>& tokens, Diagnostics& diags) {
    (void)tokens;
    (void)diags;
    // srand(((long long)new int)*time(NULL));
    // if(rand()%2)
        diags.error(tokens.begin()->loc,"张羽飞最强了");
    // TODO("parse (part 2, Inpls/parser.cpp)");
    return new CompUnit;
}

void dump(CompUnit* unit, ostream& out) {
    (void)unit;
    (void)out;
    // TODO("dump (part 2, Impls/parser.cpp)");
}


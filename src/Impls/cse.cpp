#include "headers/cse.h"

#include <map>
#include <string>
#include <vector>

#include "headers/ir_util.h"
using namespace std;

/*  表达式键: 操作码、附加信息与各操作数拼成的文字. 键相同的纯指令结果一定相同.
    标量加法与乘法可交换, 两个操作数按文字排序. 张量加法与乘法在逐元素意义下同样可交换. */
string expression_key(const Value* x) {
    vector<string> operands;
    for (const Value* op : x->ops) {
        operands.push_back(format_value(op));
    }
    const bool commutative = x->op == Opcode::ADD || x->op == Opcode::MUL;
    if (commutative && operands[1] < operands[0]) {
        swap(operands[0], operands[1]);
    }

    string key = to_string((int)x->op) + "|" + to_string((int)x->type) + "|" +
                 to_string((int)x->pred) + "|" + x->text;
    if (x->op == Opcode::BUILTIN) {
        key += "|" + x->builtin->name;
    }
    for (const string& operand : operands) {
        key += "|" + operand;
    }
    return key;
}

/* 处理一个块, 再递归处理它在支配树上的孩子. 退出时撤销本块加入的键. */
void visit_block(BasicBlock* bb, const DomTree& dt, map<string, Value*>& table, bool& changed) {
    vector<string> added;
    const vector<Value*> insts = bb->insts;
    for (Value* x : insts) {
        if (!is_pure(x) || x->op == Opcode::PHI) {
            continue;
        }

        const string key = expression_key(x);
        auto found = table.find(key);
        if (found != table.end()) {
            replace_uses(x, found->second);
            erase_inst(x);
            changed = true;
            continue;
        }
        table[key] = x;
        added.push_back(key);
    }

    auto kids = dt.children.find(bb);
    if (kids != dt.children.end()) {
        for (BasicBlock* child : kids->second) {
            visit_block(child, dt, table, changed);
        }
    }
    for (const string& key : added) {
        table.erase(key);
    }
}

bool run_cse(Function* f) {
    const DomTree dt = build_dominators(f);
    map<string, Value*> table;
    bool changed = false;
    visit_block(f->blocks[0], dt, table, changed);
    return changed;
}

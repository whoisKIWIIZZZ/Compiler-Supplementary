#include "headers/dce.h"

#include <set>
#include <vector>

#include "headers/ir_util.h"
using namespace std;

bool run_dce(Function* f) {
    set<Value*> live;
    vector<Value*> work;

    // 有副作用的指令是活的起点. 未证明的 ASSERT 也算, 因为它可能在运行时报错.
    for (BasicBlock* bb : f->blocks) {
        for (Value* x : bb->insts) {
            if (!is_pure(x)) {
                live.insert(x);
                work.push_back(x);
            }
        }
    }

    // 活的指令用到的值也是活的.
    while (!work.empty()) {
        Value* x = work.back();
        work.pop_back();
        for (Value* op : x->ops) {
            if (op->kind == ValueKind::INST && live.insert(op).second) {
                work.push_back(op);
            }
        }
    }

    // 死指令之间可能互相引用 (如循环里的 phi), 先断开全部操作数再删.
    vector<Value*> dead;
    for (BasicBlock* bb : f->blocks) {
        for (Value* x : bb->insts) {
            if (live.count(x) == 0) {
                dead.push_back(x);
            }
        }
    }
    for (Value* x : dead) {
        erase_inst(x);
    }
    return !dead.empty();
}

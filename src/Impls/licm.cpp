#include "headers/licm.h"

#include <set>
#include <vector>

#include "headers/ir_util.h"
using namespace std;

/* 可以从循环体移到预头的指令: 纯算术, 且不会因为提前执行而触发陷阱. */
bool hoistable(Value* inst) {
    if (!is_pure(inst) || inst->op == Opcode::PHI) {
        return false;
    }
    if (inst->op == Opcode::SDIV || inst->op == Opcode::SREM) {
        return false;
    }
    return true;
}

/* 把指令从当前块摘下来, 保留它的 ops 与 users. */
void detach_inst(Value* inst) {
    BasicBlock* bb = inst->parent;
    if (bb == nullptr) {
        return;
    }
    for (int i = 0; i < static_cast<int>(bb->insts.size()); ++i) {
        if (bb->insts[i] == inst) {
            bb->insts.erase(bb->insts.begin() + i);
            break;
        }
    }
    inst->parent = nullptr;
}

bool hoist_loop(Loop& loop, const DomTree& dt) {
    BasicBlock* pre = loop_preheader(loop);
    if (pre == nullptr || terminator(pre) == nullptr) {
        return false;
    }

    set<Value*> invariant;
    bool grew = true;
    while (grew) {
        grew = false;
        for (BasicBlock* bb : dt.order) {
            if (loop.block_set.count(bb) == 0) {
                continue;
            }
            for (Value* inst : bb->insts) {
                if (invariant.count(inst) != 0 || !hoistable(inst)) {
                    continue;
                }
                if (inst->users.empty()) {
                    continue;
                }
                bool all_invariant = true;
                for (Value* op : inst->ops) {
                    if (op->kind != ValueKind::INST) {
                        continue;
                    }
                    if (op->parent != nullptr && loop.block_set.count(op->parent) == 0) {
                        continue;
                    }
                    if (invariant.count(op) == 0) {
                        all_invariant = false;
                        break;
                    }
                }
                if (all_invariant) {
                    invariant.insert(inst);
                    grew = true;
                }
            }
        }
    }

    bool moved = false;
    for (BasicBlock* bb : dt.order) {
        if (loop.block_set.count(bb) == 0) {
            continue;
        }
        vector<Value*> insts = bb->insts;
        for (Value* inst : insts) {
            if (invariant.count(inst) == 0) {
                continue;
            }
            detach_inst(inst);
            insert_before(pre, terminator(pre), inst);
            moved = true;
        }
    }
    return moved;
}

bool run_licm(Function* f) {
    if (f->blocks.empty()) {
        return false;
    }

    bool changed = false;
    for (int round = 0; round < 8; ++round) {
        ensure_preheaders(f);
        DomTree dt = build_dominators(f);
        vector<Loop> loops = find_loops(f, dt);

        bool local = false;
        for (Loop& loop : loops) {
            local = hoist_loop(loop, dt) || local;
        }
        changed = changed || local;
        if (!local) {
            break;
        }
    }
    return changed;
}

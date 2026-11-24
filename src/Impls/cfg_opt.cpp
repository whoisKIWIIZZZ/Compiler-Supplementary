#include "headers/cfg_opt.h"

#include <set>
#include <vector>

#include "headers/ir_util.h"
using namespace std;

/* 条件跳转的条件已经折叠成常量, 或者两个目标相同, 就退化成无条件跳转. */
bool fold_terms(Function* f) {
    bool changed = false;
    vector<BasicBlock*> blocks = f->blocks;
    for (BasicBlock* bb : blocks) {
        Value* term = terminator(bb);
        if (term == nullptr || term->op != Opcode::CONDBR) {
            continue;
        }

        BasicBlock* taken = nullptr;
        BasicBlock* other = nullptr;
        if (term->ops[0]->kind == ValueKind::CONST) {
            bool cond = term->ops[0]->const_val != 0;
            taken = cond ? term->blocks[0] : term->blocks[1];
            other = cond ? term->blocks[1] : term->blocks[0];
        } else if (term->blocks[0] == term->blocks[1]) {
            taken = term->blocks[0];
            other = taken;
        } else {
            continue;
        }

        Value* cond = term->ops[0];
        remove_user(cond, term);
        term->ops.clear();
        if (other != taken) {
            drop_phi(other, bb);
        }
        term->blocks.clear();
        term->blocks.push_back(taken);
        term->op = Opcode::BR;
        changed = true;
    }
    return changed;
}

/* 从入口重新做可达性, 删除走不到的块; 后继 phi 里对应的入边一起清掉. */
bool remove_unreachable(Function* f) {
    if (f->blocks.empty()) {
        return false;
    }

    set<BasicBlock*> reachable;
    vector<BasicBlock*> stack;
    stack.push_back(f->blocks[0]);
    while (!stack.empty()) {
        BasicBlock* bb = stack.back();
        stack.pop_back();
        if (!reachable.insert(bb).second) {
            continue;
        }
        for (BasicBlock* succ : successors(bb)) {
            stack.push_back(succ);
        }
    }

    vector<BasicBlock*> dead;
    for (BasicBlock* bb : f->blocks) {
        if (reachable.count(bb) == 0) {
            dead.push_back(bb);
        }
    }
    for (BasicBlock* bb : dead) {
        erase_block(f, bb);
    }
    return !dead.empty();
}

/* A 只有一个后继 B, 且 B 只有 A 一个前驱时, 把 B 并进 A. */
bool merge_blocks(Function* f) {
    bool changed = false;
    bool again = true;
    while (again) {
        again = false;
        vector<BasicBlock*> blocks = f->blocks;
        for (BasicBlock* a : blocks) {
            Value* term = terminator(a);
            if (term == nullptr || term->op != Opcode::BR) {
                continue;
            }
            BasicBlock* b = term->blocks[0];
            if (b == a) {
                continue;
            }
            vector<BasicBlock*> preds = predecessors(b);
            if (preds.size() != 1 || preds[0] != a) {
                continue;
            }

            // B 的 phi 只剩 A 一个来源, 先换成对应值.
            simplify_phis(b);

            erase_inst(term);

            vector<Value*> moved = b->insts;
            b->insts.clear();
            for (Value* inst : moved) {
                inst->parent = a;
                a->insts.push_back(inst);
            }

            for (BasicBlock* succ : successors(a)) {
                rename_phi(succ, b, a);
            }

            for (int i = 0; i < static_cast<int>(f->blocks.size()); ++i) {
                if (f->blocks[i] == b) {
                    f->blocks.erase(f->blocks.begin() + i);
                    break;
                }
            }
            changed = true;
            again = true;
            break;
        }
    }
    return changed;
}

bool simplify_cfg(Function* f) {
    if (f->blocks.empty()) {
        return false;
    }

    bool changed = false;
    for (int round = 0; round < 32; ++round) {
        bool local = false;
        local = fold_terms(f) || local;
        local = remove_unreachable(f) || local;
        local = merge_blocks(f) || local;

        vector<BasicBlock*> blocks = f->blocks;
        for (BasicBlock* bb : blocks) {
            simplify_phis(bb);
        }

        changed = changed || local;
        if (!local) {
            break;
        }
    }
    return changed;
}

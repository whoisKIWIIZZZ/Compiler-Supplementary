#include "headers/dce.h"

#include <set>
#include <vector>

#include "headers/ir_util.h"
using namespace std;

/* 有可观察效果的指令: 不能因为结果没人用就删掉. */
bool root_op(Value* inst) {
    switch (inst->op) {
        case Opcode::STORE:
        case Opcode::CALL:
        case Opcode::BR:
        case Opcode::CONDBR:
        case Opcode::RET: return true;
        default: return false;
    }
}

/* 结果没人用就可以整条删除的指令. load 和 alloca 在 ToyC 里没有可观察副作用. */
bool removable(Value* inst) {
    if (is_pure(inst)) {
        return true;
    }
    return inst->op == Opcode::LOAD || inst->op == Opcode::ALLOCA;
}

/* 循环里有没有可观察操作, 或者有没有值被循环外继续使用. */
bool is_dead(const Loop& loop) {
    for (BasicBlock* bb : loop.blocks) {
        for (Value* inst : bb->insts) {
            if (inst->op == Opcode::STORE || inst->op == Opcode::CALL) {
                return false;
            }
            if (!has_result(inst)) {
                continue;
            }
            for (Value* user : inst->users) {
                if (user->parent == nullptr) {
                    continue;
                }
                if (loop.block_set.count(user->parent) == 0) {
                    return false;
                }
            }
        }
    }
    return true;
}

/*  删除一个没有副作用、没有循环外使用者的自然循环

    前提: 循环有一个只跳 header 的预头, 且只有一条出边.
    做法: 预头改成直接跳到出口; 出口 phi 里来自循环出口块的入边改标成预头.
    循环块随后不可达, 由 simplify_cfg 统一清掉. */
bool prune_loops(Function* f) {
    bool changed = false;
    for (int round = 0; round < 16; ++round) {
        DomTree dt = build_dominators(f);
        vector<Loop> loops = find_loops(f, dt);

        bool removed = false;
        for (Loop& loop : loops) {
            BasicBlock* pre = loop_preheader(loop);
            if (pre == nullptr) {
                continue;
            }

            vector<pair<BasicBlock*, BasicBlock*>> exits;
            for (BasicBlock* bb : loop.blocks) {
                for (BasicBlock* succ : successors(bb)) {
                    if (loop.block_set.count(succ) == 0) {
                        exits.push_back({bb, succ});
                    }
                }
            }
            if (exits.size() != 1 || !is_dead(loop)) {
                continue;
            }

            BasicBlock* exit_source = exits[0].first;
            BasicBlock* exit_block = exits[0].second;
            if (exit_block == pre) {
                continue;
            }
            rename_phi(exit_block, exit_source, pre);
            retarget_edge(pre, loop.header, exit_block);

            removed = true;
            changed = true;
            break;
        }
        if (!removed) {
            break;
        }
    }
    return changed;
}

bool run_dce(Function* f) {
    bool changed = prune_loops(f);

    set<Value*> live;
    vector<Value*> work;

    for (BasicBlock* bb : f->blocks) {
        for (Value* inst : bb->insts) {
            if (root_op(inst)) {
                live.insert(inst);
                work.push_back(inst);
            }
        }
    }

    while (!work.empty()) {
        Value* inst = work.back();
        work.pop_back();
        for (Value* op : inst->ops) {
            if (op->kind != ValueKind::INST || op->parent == nullptr) {
                continue;
            }
            if (live.insert(op).second) {
                work.push_back(op);
            }
        }
    }

    for (BasicBlock* bb : f->blocks) {
        for (int i = 0; i < static_cast<int>(bb->insts.size());) {
            Value* inst = bb->insts[i];
            if (live.count(inst) == 0 && removable(inst)) {
                erase_inst(inst);
                changed = true;
                continue;
            }
            i += 1;
        }
    }
    return changed;
}

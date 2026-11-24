#include "headers/unswitch.h"

#include <set>
#include <vector>

#include "headers/ir_util.h"
using namespace std;

struct SwitchPlan {
    Loop loop;
    BasicBlock* branch_block = nullptr;
    Value* cond = nullptr;
    BasicBlock* pre = nullptr;
    BasicBlock* exit_block = nullptr;
    BasicBlock* exit_source = nullptr;
};

bool exit_ok(const SwitchPlan& plan, const set<BasicBlock*>& region);

int block_count(const Loop& loop) {
    int count = 0;
    for (BasicBlock* bb : loop.blocks) {
        count += static_cast<int>(bb->insts.size());
    }
    return count;
}

bool find_plan(Function* f, const DomTree& dt, vector<Loop>& loops, SwitchPlan& plan) {
    if (f->blocks.empty()) {
        return false;
    }
    int total = 0;
    for (BasicBlock* bb : f->blocks) {
        total += static_cast<int>(bb->insts.size());
    }

    for (Loop& loop : loops) {
        BasicBlock* pre = loop_preheader(loop);
        if (pre == nullptr || terminator(pre) == nullptr) {
            continue;
        }
        if (block_count(loop) > 120 || total > 1500) {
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
        if (exits.size() != 1) {
            continue;
        }
        BasicBlock* exit_source = exits[0].first;
        BasicBlock* exit_block = exits[0].second;

        bool preds_inside = true;
        for (BasicBlock* pred : predecessors(exit_block)) {
            if (loop.block_set.count(pred) == 0) {
                preds_inside = false;
            }
        }
        if (!preds_inside) {
            continue;
        }

        bool found = false;
        for (BasicBlock* bb : loop.blocks) {
            Value* term = terminator(bb);
            if (term == nullptr || term->op != Opcode::CONDBR) {
                continue;
            }
            if (term->blocks[0] == term->blocks[1]) {
                continue;
            }
            if (loop.block_set.count(term->blocks[0]) == 0 ||
                loop.block_set.count(term->blocks[1]) == 0) {
                continue;
            }
            Value* cond = term->ops[0];
            if (cond->kind == ValueKind::CONST) {
                continue;
            }
            if (cond->kind == ValueKind::INST) {
                if (cond->parent == nullptr || loop.block_set.count(cond->parent) != 0) {
                    continue;
                }
                if (!dominates(dt, cond->parent, pre)) {
                    continue;
                }
            }

            plan.loop = loop;
            plan.branch_block = bb;
            plan.cond = cond;
            plan.pre = pre;
            plan.exit_block = exit_block;
            plan.exit_source = exit_source;
            set<BasicBlock*> region(loop.block_set.begin(), loop.block_set.end());
            found = exit_ok(plan, region);
            break;
        }
        if (found) {
            return true;
        }
    }
    return false;
}

/* 循环内定义、循环外会读到的 i32 值需要出口 phi. 非 i32 值遇到这种使用就放弃本次版本化. */
bool exit_ok(const SwitchPlan& plan, const set<BasicBlock*>& region) {
    for (BasicBlock* bb : plan.loop.blocks) {
        for (Value* inst : bb->insts) {
            if (!has_result(inst)) {
                continue;
            }
            for (Value* user : inst->users) {
                if (user->parent == nullptr || region.count(user->parent) != 0) {
                    continue;
                }
                if (user->parent == plan.exit_block && user->op == Opcode::PHI) {
                    continue;
                }
                if (inst->type != IRType::I32) {
                    return false;
                }
            }
        }
    }
    return true;
}

bool apply_plan(Function* f, SwitchPlan& plan) {
    set<BasicBlock*> region(plan.loop.block_set.begin(), plan.loop.block_set.end());

    Value* old_term = terminator(plan.pre);
    if (old_term == nullptr || old_term->op != Opcode::BR) {
        return false;
    }

    CloneMap cm = clone_blocks(f, plan.loop.blocks, "unswitch.", {}, true);
    BasicBlock* clone_header = cm.blocks[plan.loop.header];

    erase_inst(old_term);

    Value* branch = make_inst(Opcode::CONDBR, IRType::VOID, f, "");
    add_operand(branch, plan.cond);
    branch->blocks.push_back(plan.loop.header);
    branch->blocks.push_back(clone_header);
    append_inst(plan.pre, branch);

    Value* truth = make_const(IRType::I1, 1);
    Value* falsity = make_const(IRType::I1, 0);

    // 原循环走 true, 克隆走 false.
    for (BasicBlock* bb : plan.loop.blocks) {
        for (Value* inst : bb->insts) {
            for (int i = 0; i < static_cast<int>(inst->ops.size()); ++i) {
                if (inst->ops[i] == plan.cond) {
                    set_operand(inst, i, truth);
                }
            }
        }
    }
    for (BasicBlock* src : plan.loop.blocks) {
        BasicBlock* copy = cm.blocks[src];
        for (Value* inst : copy->insts) {
            for (int i = 0; i < static_cast<int>(inst->ops.size()); ++i) {
                if (inst->ops[i] == plan.cond) {
                    set_operand(inst, i, falsity);
                }
            }
        }
    }

    // 循环里定义、外面还要用的值: 在出口块按两个版本合并.
    vector<pair<Value*, Value*>> merges;  // (原值, 出口 phi)
    for (BasicBlock* bb : plan.loop.blocks) {
        for (Value* inst : bb->insts) {
            if (!has_result(inst) || inst->type != IRType::I32) {
                continue;
            }
            bool outside = false;
            for (Value* user : inst->users) {
                if (user->parent == nullptr || region.count(user->parent) != 0) {
                    continue;
                }
                if (user->parent == plan.exit_block && user->op == Opcode::PHI) {
                    continue;
                }
                outside = true;
            }
            if (!outside) {
                continue;
            }

            Value* merge = make_inst(Opcode::PHI, IRType::I32, f, inst->name + ".exit");
            insert_phi(plan.exit_block, merge);
            add_incoming(merge, inst, plan.exit_source);
            add_incoming(merge, cm.values[inst], cm.blocks[plan.exit_source]);
            merges.push_back({inst, merge});
        }
    }

    set<BasicBlock*> clones;
    for (auto& item : cm.blocks) {
        clones.insert(item.second);
    }

    for (auto& item : merges) {
        Value* original = item.first;
        Value* merge = item.second;
        for (BasicBlock* bb : f->blocks) {
            if (region.count(bb) != 0 || clones.count(bb) != 0) {
                continue;
            }
            for (Value* inst : bb->insts) {
                if (bb == plan.exit_block && inst->op == Opcode::PHI) {
                    continue;
                }
                for (int i = 0; i < static_cast<int>(inst->ops.size()); ++i) {
                    if (inst->ops[i] == original) {
                        set_operand(inst, i, merge);
                    }
                }
            }
        }
    }

    return true;
}

bool unswitch_loops(Function* f) {
    bool changed = false;
    for (int round = 0; round < 3; ++round) {
        ensure_preheaders(f);
        DomTree dt = build_dominators(f);
        vector<Loop> loops = find_loops(f, dt);

        SwitchPlan plan;
        if (!find_plan(f, dt, loops, plan)) {
            break;
        }
        if (!apply_plan(f, plan)) {
            break;
        }
        changed = true;
    }
    return changed;
}

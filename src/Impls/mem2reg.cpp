#include "headers/mem2reg.h"

#include <map>
#include <set>
#include <vector>

#include "headers/ir_util.h"
using namespace std;

/*  alloca 能不能提升

    条件: 每次使用都是 "load 它" 或 "把值 store 进它".
    ToyTensor 没有取地址, 所以每个 alloca 都满足. */
bool promotable(Value* alloca) {
    for (Value* user : alloca->users) {
        if (user->op == Opcode::LOAD && user->ops[0] == alloca) {
            continue;
        }
        if (user->op == Opcode::STORE && user->ops.size() == 2 && user->ops[1] == alloca) {
            continue;
        }
        return false;
    }
    return true;
}

/* 支配边界: DF[b] 是所有满足 "b 支配某个前驱, 但不严格支配该块" 的块. */
map<BasicBlock*, set<BasicBlock*>> build_frontier(const DomTree& dt) {
    map<BasicBlock*, set<BasicBlock*>> frontier;
    for (BasicBlock* bb : dt.order) {
        vector<BasicBlock*> preds = predecessors(bb);
        if (preds.size() < 2) {
            continue;
        }
        BasicBlock* stop = dt.idom.at(bb);
        for (BasicBlock* pred : preds) {
            BasicBlock* runner = pred;
            while (runner != nullptr && runner != stop) {
                frontier[runner].insert(bb);
                if (dt.idom.count(runner) == 0) {
                    break;
                }
                runner = dt.idom.at(runner);
            }
        }
    }
    return frontier;
}

/* 变量在当前位置的值. 栈空说明这条路径上还没有定义, 用 UNDEF 占位. */
Value* stack_top(const vector<Value*>& stack) {
    if (!stack.empty()) {
        return stack.back();
    }
    Value* undef = new Value;
    undef->kind = ValueKind::UNDEF;
    return undef;
}

/* 沿支配树递归重命名. 每个可提升变量一个栈, 块入口压 phi, store 压新值, 出块恢复. */
void rename_block(BasicBlock* bb, const DomTree& dt, const vector<Value*>& promoted,
                  map<BasicBlock*, map<Value*, Value*>>& phi_of,
                  map<Value*, vector<Value*>>& stacks) {
    map<Value*, size_t> saved;
    for (Value* alloca : promoted) {
        saved[alloca] = stacks[alloca].size();
        auto it = phi_of[bb].find(alloca);
        if (it != phi_of[bb].end()) {
            stacks[alloca].push_back(it->second);
        }
    }

    // 第一遍: 用栈顶值替换 load, 把 store 的值压栈. 先拷一份指令表, 下面会删指令.
    const vector<Value*> insts = bb->insts;
    for (Value* inst : insts) {
        if (inst->op == Opcode::LOAD && stacks.count(inst->ops[0]) != 0) {
            replace_uses(inst, stack_top(stacks[inst->ops[0]]));
            erase_inst(inst);
        } else if (inst->op == Opcode::STORE && stacks.count(inst->ops[1]) != 0) {
            stacks[inst->ops[1]].push_back(inst->ops[0]);
            erase_inst(inst);
        }
    }

    // 第二遍: 给后继的 phi 填入当前栈顶值.
    for (BasicBlock* succ : successors(bb)) {
        auto it = phi_of.find(succ);
        if (it == phi_of.end()) {
            continue;
        }
        for (Value* alloca : promoted) {
            auto phi_it = it->second.find(alloca);
            if (phi_it == it->second.end()) {
                continue;
            }
            add_incoming(phi_it->second, stack_top(stacks[alloca]), bb);
        }
    }

    auto kids = dt.children.find(bb);
    if (kids != dt.children.end()) {
        for (BasicBlock* child : kids->second) {
            rename_block(child, dt, promoted, phi_of, stacks);
        }
    }

    for (Value* alloca : promoted) {
        while (stacks[alloca].size() > saved[alloca]) {
            stacks[alloca].pop_back();
        }
    }
}

/*  删掉没有真正使用者的 phi, 得到剪枝 SSA

    支配边界只看定义不看使用, 会给只在循环体内用到的变量也插上 phi.
    从非 phi 指令用到的 phi 出发反向标记, 没被标记的都可以删. */
void prune_phis(Function* f) {
    set<Value*> live;
    vector<Value*> work;
    auto mark = [&](const Value* user) {
        for (Value* op : user->ops) {
            if (op->kind == ValueKind::INST && op->op == Opcode::PHI && live.insert(op).second) {
                work.push_back(op);
            }
        }
    };

    vector<Value*> phis;
    for (BasicBlock* bb : f->blocks) {
        for (Value* x : bb->insts) {
            if (x->op == Opcode::PHI) {
                phis.push_back(x);
            } else {
                mark(x);
            }
        }
    }
    while (!work.empty()) {
        Value* phi = work.back();
        work.pop_back();
        mark(phi);
    }

    for (Value* phi : phis) {
        if (live.count(phi) == 0) {
            erase_inst(phi);
        }
    }
}

void mem2reg(Function* f) {
    if (f->blocks.empty()) {
        return;
    }

    DomTree dt = build_dominators(f);
    map<BasicBlock*, set<BasicBlock*>> frontier = build_frontier(dt);

    vector<Value*> promoted;
    for (Value* inst : f->blocks[0]->insts) {
        if (inst->op != Opcode::ALLOCA) {
            continue;
        }
        if (promotable(inst)) {
            promoted.push_back(inst);
        }
    }
    if (promoted.empty()) {
        return;
    }

    // 每个变量在哪些块里有定义 (store), 以及插过哪些 phi.
    map<BasicBlock*, map<Value*, Value*>> phi_of;

    for (Value* alloca : promoted) {
        set<BasicBlock*> def_blocks;
        for (BasicBlock* bb : dt.order) {
            for (Value* inst : bb->insts) {
                if (inst->op == Opcode::STORE && inst->ops.size() == 2 && inst->ops[1] == alloca) {
                    def_blocks.insert(bb);
                }
            }
        }

        // 迭代支配边界, 求 phi 插入位置.
        set<BasicBlock*> has_phi;
        vector<BasicBlock*> work;
        set<BasicBlock*> in_work;
        for (BasicBlock* bb : def_blocks) {
            work.push_back(bb);
            in_work.insert(bb);
        }

        while (!work.empty()) {
            BasicBlock* bb = work.back();
            work.pop_back();
            in_work.erase(bb);
            for (BasicBlock* join : dt.order) {
                if (frontier[bb].count(join) == 0) {
                    continue;
                }
                if (has_phi.count(join) != 0) {
                    continue;
                }
                Value* phi = make_inst(Opcode::PHI, alloca->elem, f, alloca->hint);
                phi->loc = alloca->loc;
                insert_phi(join, phi);
                phi_of[join][alloca] = phi;
                has_phi.insert(join);
                if (def_blocks.count(join) == 0 && in_work.count(join) == 0) {
                    work.push_back(join);
                    in_work.insert(join);
                }
            }
        }
    }

    map<Value*, vector<Value*>> stacks;
    for (Value* alloca : promoted) {
        stacks[alloca] = {};
    }
    rename_block(f->blocks[0], dt, promoted, phi_of, stacks);

    // 所有 load / store 已经消失, alloca 不再有使用者, 可以删掉.
    for (Value* alloca : promoted) {
        if (alloca->users.empty()) {
            erase_inst(alloca);
        }
    }

    for (BasicBlock* bb : dt.order) {
        simplify_phis(bb);
    }
    prune_phis(f);
}

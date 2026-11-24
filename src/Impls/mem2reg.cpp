#include "headers/mem2reg.h"

#include <map>
#include <set>
#include <vector>

#include "headers/ir_util.h"
using namespace std;

/*  alloca 能不能提升

    条件: 地址不逃逸, 且每次使用都是 "load 它" 或 "把值 store 进它".
    ToyC 没有取地址, 所以入口块的每个标量 alloca 都满足. */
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

    // 第一遍: 替换 load, 记录 store 的新值. 迭代器用下标, 删除后不前进.
    for (int i = 0; i < static_cast<int>(bb->insts.size());) {
        Value* inst = bb->insts[i];
        if (inst->op == Opcode::LOAD && inst->ops[0]->kind == ValueKind::INST &&
            inst->ops[0]->op == Opcode::ALLOCA) {
            Value* alloca = inst->ops[0];
            bool is_promoted = false;
            for (Value* p : promoted) {
                if (p == alloca) {
                    is_promoted = true;
                }
            }
            if (!is_promoted) {
                i += 1;
                continue;
            }
            Value* value = nullptr;
            vector<Value*>& stack = stacks[alloca];
            if (!stack.empty()) {
                value = stack.back();
            } else {
                // 第三部分的声明一定会先写 0; 走到这里说明有不可达路径外的非法读.
                value = make_const(IRType::I32, 0);
            }
            replace_uses(inst, value);
            erase_inst(inst);
            continue;
        }

        if (inst->op == Opcode::STORE && inst->ops.size() == 2 &&
            inst->ops[1]->kind == ValueKind::INST && inst->ops[1]->op == Opcode::ALLOCA) {
            Value* alloca = inst->ops[1];
            bool is_promoted = false;
            for (Value* p : promoted) {
                if (p == alloca) {
                    is_promoted = true;
                }
            }
            if (!is_promoted) {
                i += 1;
                continue;
            }
            stacks[alloca].push_back(inst->ops[0]);
            erase_inst(inst);
            continue;
        }

        i += 1;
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
            Value* value = make_const(IRType::I32, 0);
            vector<Value*>& stack = stacks[alloca];
            if (!stack.empty()) {
                value = stack.back();
            }
            add_incoming(phi_it->second, value, bb);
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
            for (BasicBlock* join : frontier[bb]) {
                if (has_phi.count(join) != 0) {
                    continue;
                }
                Value* phi = make_inst(Opcode::PHI, IRType::I32, f, alloca->name);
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

    set<BasicBlock*> phi_blocks;
    for (auto& item : phi_of) {
        phi_blocks.insert(item.first);
    }
    for (BasicBlock* bb : phi_blocks) {
        simplify_phis(bb);
    }
}

#include "headers/ir_util.h"

#include <algorithm>

using namespace std;

// ---------------------------------------------------------------- 支配树

/* 从入口做一次后序遍历, 递归深度受函数块数限制. */
void post_visit(BasicBlock* bb, set<BasicBlock*>& seen, vector<BasicBlock*>& post) {
    seen.insert(bb);
    for (BasicBlock* s : successors(bb)) {
        if (seen.count(s) == 0) {
            post_visit(s, seen, post);
        }
    }
    post.push_back(bb);
}

/* 先序遍历支配树, 记下每棵子树的范围, 之后 O(1) 判断支配. */
void pre_visit(BasicBlock* bb, int& counter, DomTree& dt) {
    dt.dfs_in[bb] = counter;
    counter += 1;
    dt.order.push_back(bb);
    for (BasicBlock* child : dt.children[bb]) {
        pre_visit(child, counter, dt);
    }
    dt.dfs_out[bb] = counter;
    counter += 1;
}

/* 两个块沿 idom 链上溯到最近公共支配者. 只在两者都已算出 idom 时调用. */
BasicBlock* intersect(BasicBlock* a, BasicBlock* b, const map<BasicBlock*, BasicBlock*>& idom,
                      const map<BasicBlock*, int>& rpo_index) {
    while (a != b) {
        while (rpo_index.at(a) > rpo_index.at(b)) {
            a = idom.at(a);
        }
        while (rpo_index.at(b) > rpo_index.at(a)) {
            b = idom.at(b);
        }
    }
    return a;
}

DomTree build_dominators(Function* f) {
    DomTree dt;
    if (f->blocks.empty()) {
        return dt;
    }

    vector<BasicBlock*> post;
    set<BasicBlock*> seen;
    post_visit(f->blocks[0], seen, post);
    reverse(post.begin(), post.end());

    map<BasicBlock*, int> rpo_index;
    for (int i = 0; i < (int)post.size(); ++i) {
        rpo_index[post[i]] = i;
    }

    BasicBlock* entry = f->blocks[0];
    dt.idom[entry] = entry;

    bool changed = true;
    while (changed) {
        changed = false;
        for (BasicBlock* bb : post) {
            if (bb == entry) {
                continue;
            }

            BasicBlock* new_idom = nullptr;
            for (BasicBlock* pred : predecessors(bb)) {
                if (rpo_index.count(pred) == 0 || dt.idom.count(pred) == 0) {
                    continue;
                }
                if (new_idom == nullptr) {
                    new_idom = pred;
                } else {
                    new_idom = intersect(pred, new_idom, dt.idom, rpo_index);
                }
            }

            if (new_idom != nullptr && dt.idom[bb] != new_idom) {
                dt.idom[bb] = new_idom;
                changed = true;
            }
        }
    }

    // 按先序编号把子节点排好, 避免依赖 map 的指针顺序.
    map<BasicBlock*, int> dfs_hint;
    for (int i = 0; i < (int)post.size(); ++i) {
        dfs_hint[post[i]] = i;
    }
    for (BasicBlock* bb : post) {
        if (bb == entry) {
            continue;
        }
        BasicBlock* parent = dt.idom[bb];
        if (parent != nullptr) {
            dt.children[parent].push_back(bb);
        }
    }
    for (auto& entry_children : dt.children) {
        vector<BasicBlock*>& kids = entry_children.second;
        sort(kids.begin(), kids.end(),
             [&](BasicBlock* a, BasicBlock* b) { return dfs_hint[a] < dfs_hint[b]; });
    }

    int counter = 0;
    pre_visit(entry, counter, dt);
    return dt;
}

bool dominates(const DomTree& dt, BasicBlock* a, BasicBlock* b) {
    auto ia = dt.dfs_in.find(a);
    auto ib = dt.dfs_in.find(b);
    if (ia == dt.dfs_in.end() || ib == dt.dfs_in.end()) {
        return false;
    }
    return dt.dfs_in.at(a) <= dt.dfs_in.at(b) && dt.dfs_out.at(b) <= dt.dfs_out.at(a);
}

// ---------------------------------------------------------------- 指令插入

void insert_before(BasicBlock* bb, Value* pos, Value* inst) {
    for (int i = 0; i < (int)(bb->insts.size()); ++i) {
        if (bb->insts[i] == pos) {
            inst->parent = bb;
            bb->insts.insert(bb->insts.begin() + i, inst);
            return;
        }
    }
    append_inst(bb, inst);
}

void insert_phi(BasicBlock* bb, Value* phi) {
    int at = 0;
    while (at < (int)(bb->insts.size()) && bb->insts[at]->op == Opcode::PHI) {
        at += 1;
    }
    phi->parent = bb;
    bb->insts.insert(bb->insts.begin() + at, phi);
}

void append_inst(BasicBlock* bb, Value* inst) {
    inst->parent = bb;
    bb->insts.push_back(inst);
}

// ---------------------------------------------------------------- phi 维护

void add_incoming(Value* phi, Value* value, BasicBlock* from) {
    add_operand(phi, value);
    phi->blocks.push_back(from);
}

void remove_incoming(Value* phi, int index) {
    remove_user(phi->ops[index], phi);
    phi->ops.erase(phi->ops.begin() + index);
    phi->blocks.erase(phi->blocks.begin() + index);
}

void simplify_phis(BasicBlock* bb) {
    const vector<Value*> insts = bb->insts;
    for (Value* phi : insts) {
        if (phi->op != Opcode::PHI) {
            break;
        }

        // 除自己以外只有一个来源值时, phi 就等于那个值.
        Value* only = nullptr;
        bool trivial = true;
        for (Value* op : phi->ops) {
            if (op == phi || op == only) {
                continue;
            }
            if (only != nullptr) {
                trivial = false;
                break;
            }
            only = op;
        }
        if (trivial && only != nullptr) {
            replace_uses(phi, only);
            erase_inst(phi);
        }
    }
}

void drop_edge(BasicBlock* succ, BasicBlock* pred) {
    for (Value* phi : succ->insts) {
        if (phi->op != Opcode::PHI) {
            break;
        }
        for (int i = (int)phi->ops.size() - 1; i >= 0; --i) {
            if (phi->blocks[i] == pred) {
                remove_incoming(phi, i);
            }
        }
    }
}

bool prune_blocks(Function* f) {
    vector<BasicBlock*> post;
    set<BasicBlock*> seen;
    post_visit(f->blocks[0], seen, post);
    if (seen.size() == f->blocks.size()) {
        return false;
    }

    vector<BasicBlock*> kept;
    vector<BasicBlock*> removed;
    for (BasicBlock* bb : f->blocks) {
        if (seen.count(bb) != 0) {
            kept.push_back(bb);
        } else {
            removed.push_back(bb);
        }
    }

    // 先断开不可达块到可达块的边, 再清掉块内指令的 users 记录.
    for (BasicBlock* bb : removed) {
        for (BasicBlock* succ : successors(bb)) {
            drop_edge(succ, bb);
        }
    }
    for (BasicBlock* bb : removed) {
        while (!bb->insts.empty()) {
            erase_inst(bb->insts.back());
        }
    }
    f->blocks = kept;

    // 汇合块或出口块被删掉, 说明没有路径到达那里.
    for (BasicBlock* bb : f->blocks) {
        if (bb->follow != nullptr && seen.count(bb->follow) == 0) {
            bb->follow = nullptr;
        }
        Value* last = terminator(bb);
        if (last->merge != nullptr && seen.count(last->merge) == 0) {
            last->merge = nullptr;
        }
        simplify_phis(bb);
    }
    return true;
}

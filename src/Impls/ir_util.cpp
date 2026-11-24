#include "headers/ir_util.h"

#include <algorithm>

using namespace std;

// ---------------------------------------------------------------- 支配树

/* 从入口做一次后序遍历, 递归深度受函数块数限制, ToyC 的程序不会太深. */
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
    for (int i = 0; i < static_cast<int>(post.size()); ++i) {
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
    for (int i = 0; i < static_cast<int>(post.size()); ++i) {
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
        sort(kids.begin(), kids.end(), [&](BasicBlock* a, BasicBlock* b) {
            return dfs_hint[a] < dfs_hint[b];
        });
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

// ---------------------------------------------------------------- 自然循环

vector<Loop> find_loops(Function* f, const DomTree& dt) {
    map<BasicBlock*, Loop> by_header;
    map<BasicBlock*, vector<BasicBlock*>> tails;

    for (BasicBlock* bb : dt.order) {
        for (BasicBlock* succ : successors(bb)) {
            // 回边: 后继支配当前块.
            if (!dominates(dt, succ, bb)) {
                continue;
            }
            tails[succ].push_back(bb);
        }
    }

    for (auto& item : tails) {
        BasicBlock* header = item.first;
        Loop loop;
        loop.header = header;
        loop.block_set.insert(header);

        vector<BasicBlock*> stack = item.second;
        while (!stack.empty()) {
            BasicBlock* bb = stack.back();
            stack.pop_back();
            if (bb == header || loop.block_set.count(bb) != 0) {
                continue;
            }
            loop.block_set.insert(bb);
            for (BasicBlock* pred : predecessors(bb)) {
                if (loop.block_set.count(pred) == 0) {
                    stack.push_back(pred);
                }
            }
        }

        by_header[header] = loop;
    }

    vector<Loop> loops;
    for (BasicBlock* bb : f->blocks) {
        auto it = by_header.find(bb);
        if (it == by_header.end()) {
            continue;
        }
        Loop& loop = it->second;
        loop.blocks.clear();
        for (BasicBlock* member : f->blocks) {
            if (loop.block_set.count(member) != 0) {
                loop.blocks.push_back(member);
            }
        }
        loops.push_back(loop);
    }

    sort(loops.begin(), loops.end(), [](const Loop& a, const Loop& b) {
        return a.blocks.size() < b.blocks.size();
    });
    return loops;
}

/*  给一个循环插入预头

    过程:
      · 只有一个循环外前驱且它只跳 header 时, 它本身就是预头.
      · 否则新建一个块, 把 header 的 phi 里来自循环外的入边搬到新块的同名 phi,
        header 改为只从新块取一个值; 再把所有循环外前驱的边改指新块.
    输出: 新插入的预头; 不需要插入时返回已有预头; 没有循环外前驱返回 nullptr. */
BasicBlock* build_preheader(Function* f, const Loop& loop, bool& created) {
    created = false;
    BasicBlock* header = loop.header;
    vector<BasicBlock*> outside;
    for (BasicBlock* pred : predecessors(header)) {
        if (loop.block_set.count(pred) == 0) {
            outside.push_back(pred);
        }
    }
    if (outside.empty()) {
        return nullptr;
    }
    if (outside.size() == 1) {
        vector<BasicBlock*> succs = successors(outside[0]);
        if (succs.size() == 1 && succs[0] == header) {
            return outside[0];
        }
    }

    BasicBlock* pre = add_block(f, "pre." + header->name);

    vector<Value*> phis;
    for (Value* inst : header->insts) {
        if (inst->op != Opcode::PHI) {
            break;
        }
        phis.push_back(inst);
    }

    for (Value* phi : phis) {
        Value* merged = make_inst(Opcode::PHI, IRType::I32, f, header->name + ".pre");
        insert_phi(pre, merged);
        for (int i = static_cast<int>(phi->ops.size()) - 1; i >= 0; --i) {
            if (loop.block_set.count(phi->blocks[i]) != 0) {
                continue;
            }
            add_incoming(merged, phi->ops[i], phi->blocks[i]);
            remove_incoming(phi, i);
        }
        add_incoming(phi, merged, pre);
    }

    for (BasicBlock* pred : outside) {
        retarget_edge(pred, header, pre);
    }
    Value* jump = make_inst(Opcode::BR, IRType::VOID, f, "");
    jump->blocks.push_back(header);
    append_inst(pre, jump);

    created = true;
    return pre;
}

bool ensure_preheaders(Function* f) {
    bool any = false;
    for (int round = 0; round < 16; ++round) {
        DomTree dt = build_dominators(f);
        vector<Loop> loops = find_loops(f, dt);
        bool added = false;
        for (const Loop& loop : loops) {
            bool created = false;
            build_preheader(f, loop, created);
            added = added || created;
        }
        any = any || added;
        if (!added) {
            break;
        }
    }
    return any;
}

BasicBlock* loop_preheader(const Loop& loop) {
    BasicBlock* found = nullptr;
    for (BasicBlock* pred : predecessors(loop.header)) {
        if (loop.block_set.count(pred) != 0) {
            continue;
        }
        if (found != nullptr) {
            return nullptr;
        }
        vector<BasicBlock*> succs = successors(pred);
        if (succs.size() != 1 || succs[0] != loop.header) {
            return nullptr;
        }
        found = pred;
    }
    return found;
}

// ---------------------------------------------------------------- 指令插入

/* 这条指令是否产生一个需要名字的结果. */
bool result_op(Opcode op, IRType type) {
    switch (op) {
        case Opcode::STORE:
        case Opcode::BR:
        case Opcode::CONDBR:
        case Opcode::RET: return false;
        case Opcode::CALL: return type != IRType::VOID;
        default: return true;
    }
}

Value* make_inst(Opcode op, IRType type, Function* f, const string& hint) {
    Value* x = new Value;
    x->kind = ValueKind::INST;
    x->op = op;
    x->type = type;
    if (result_op(op, type)) {
        x->name = unique_name(f, hint);
    }
    return x;
}

Value* make_const(IRType type, long long value) {
    Value* c = new Value;
    c->kind = ValueKind::CONST;
    c->type = type;
    c->const_val = value;
    return c;
}

void insert_before(BasicBlock* bb, Value* pos, Value* inst) {
    for (int i = 0; i < static_cast<int>(bb->insts.size()); ++i) {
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
    while (at < static_cast<int>(bb->insts.size()) && bb->insts[at]->op == Opcode::PHI) {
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
    set<BasicBlock*> preds;
    for (BasicBlock* pred : predecessors(bb)) {
        preds.insert(pred);
    }

    vector<Value*> phis;
    for (Value* inst : bb->insts) {
        if (inst->op != Opcode::PHI) {
            break;
        }
        phis.push_back(inst);
    }

    for (Value* phi : phis) {
        // 先删掉来源已经不是前驱的入边.
        for (int i = static_cast<int>(phi->ops.size()) - 1; i >= 0; --i) {
            if (preds.count(phi->blocks[i]) == 0) {
                remove_incoming(phi, i);
            }
        }

        // 同一前驱块只保留一项.
        for (int i = static_cast<int>(phi->blocks.size()) - 1; i >= 0; --i) {
            for (int j = 0; j < i; ++j) {
                if (phi->blocks[i] == phi->blocks[j]) {
                    remove_incoming(phi, i);
                    break;
                }
            }
        }

        if (phi->ops.empty()) {
            Value* zero = make_const(phi->type, 0);
            if (phi != zero) {
                replace_uses(phi, zero);
            }
            erase_inst(phi);
            continue;
        }

        if (phi->ops.size() == 1) {
            Value* only = phi->ops[0];
            if (only != phi) {
                replace_uses(phi, only);
                erase_inst(phi);
            }
            continue;
        }

        Value* first = phi->ops[0];
        bool same = true;
        for (Value* other : phi->ops) {
            if (first->kind == ValueKind::CONST && other->kind == ValueKind::CONST) {
                if (first->const_val != other->const_val) {
                    same = false;
                }
            } else if (first != other) {
                same = false;
            }
        }
        if (same && first != phi) {
            replace_uses(phi, first);
            erase_inst(phi);
        }
    }
}

void drop_phi(BasicBlock* succ, BasicBlock* pred) {
    vector<Value*> phis;
    for (Value* inst : succ->insts) {
        if (inst->op != Opcode::PHI) {
            break;
        }
        phis.push_back(inst);
    }
    for (Value* phi : phis) {
        for (int i = static_cast<int>(phi->ops.size()) - 1; i >= 0; --i) {
            if (phi->blocks[i] == pred) {
                remove_incoming(phi, i);
            }
        }
    }
    simplify_phis(succ);
}

void rename_phi(BasicBlock* succ, BasicBlock* old_pred, BasicBlock* new_pred) {
    for (Value* inst : succ->insts) {
        if (inst->op != Opcode::PHI) {
            break;
        }
        for (BasicBlock*& from : inst->blocks) {
            if (from == old_pred) {
                from = new_pred;
            }
        }
    }
}

// ---------------------------------------------------------------- CFG 维护

void retarget_edge(BasicBlock* bb, BasicBlock* from, BasicBlock* to) {
    Value* term = terminator(bb);
    if (term == nullptr) {
        return;
    }
    for (BasicBlock*& target : term->blocks) {
        if (target == from) {
            target = to;
        }
    }
}

void erase_block(Function* f, BasicBlock* bb) {
    vector<BasicBlock*> succs = successors(bb);
    for (BasicBlock* succ : succs) {
        drop_phi(succ, bb);
    }

    while (!bb->insts.empty()) {
        erase_inst(bb->insts.back());
    }

    for (int i = 0; i < static_cast<int>(f->blocks.size()); ++i) {
        if (f->blocks[i] == bb) {
            f->blocks.erase(f->blocks.begin() + i);
            break;
        }
    }
}

// ---------------------------------------------------------------- 区域克隆

CloneMap clone_blocks(Function* dst, const vector<BasicBlock*>& region, const string& prefix,
                      const map<Value*, Value*>& external, bool link_exits) {
    CloneMap cm;
    set<BasicBlock*> region_set;
    for (BasicBlock* bb : region) {
        region_set.insert(bb);
    }

    for (BasicBlock* src : region) {
        BasicBlock* copy = new BasicBlock;
        copy->name = unique_name(dst, prefix + src->name);
        copy->parent = dst;
        dst->blocks.push_back(copy);
        cm.blocks[src] = copy;
    }

    map<Value*, Value*> const_map;
    vector<pair<Value*, Value*>> pending;  // (源指令, 新指令)

    for (BasicBlock* src : region) {
        for (Value* inst : src->insts) {
            Value* fresh = new Value;
            fresh->kind = ValueKind::INST;
            fresh->type = inst->type;
            fresh->op = inst->op;
            fresh->pred = inst->pred;
            fresh->callee = inst->callee;
            if (!inst->name.empty()) {
                fresh->name = unique_name(dst, prefix + inst->name);
            }
            cm.values[inst] = fresh;
            pending.push_back({inst, fresh});
        }
    }

    auto map_value = [&](Value* v) -> Value* {
        auto it = cm.values.find(v);
        if (it != cm.values.end()) {
            return it->second;
        }
        auto ext = external.find(v);
        if (ext != external.end()) {
            return ext->second;
        }
        if (v->kind == ValueKind::CONST) {
            auto cached = const_map.find(v);
            if (cached != const_map.end()) {
                return cached->second;
            }
            Value* fresh = make_const(v->type, v->const_val);
            const_map[v] = fresh;
            return fresh;
        }
        return v;
    };

    for (auto& item : pending) {
        Value* src = item.first;
        Value* fresh = item.second;
        for (Value* op : src->ops) {
            add_operand(fresh, map_value(op));
        }
        for (BasicBlock* target : src->blocks) {
            auto it = cm.blocks.find(target);
            fresh->blocks.push_back(it == cm.blocks.end() ? target : it->second);
        }
        append_inst(cm.blocks[src->parent], fresh);
    }

    if (link_exits) {
        for (BasicBlock* src : region) {
            BasicBlock* copy = cm.blocks[src];
            for (BasicBlock* succ : successors(src)) {
                if (cm.blocks.count(succ) != 0) {
                    continue;
                }
                for (Value* phi : succ->insts) {
                    if (phi->op != Opcode::PHI) {
                        break;
                    }
                    for (int i = 0; i < static_cast<int>(phi->ops.size()); ++i) {
                        if (phi->blocks[i] != src) {
                            continue;
                        }
                        add_incoming(phi, map_value(phi->ops[i]), copy);
                        break;
                    }
                }
            }
        }
    }

    return cm;
}

bool has_alloca(Function* f) {
    for (BasicBlock* bb : f->blocks) {
        for (Value* inst : bb->insts) {
            if (inst->op == Opcode::ALLOCA) {
                return true;
            }
        }
    }
    return false;
}

bool is_pure(Value* x) {
    if (x->kind != ValueKind::INST) {
        return false;
    }
    switch (x->op) {
        case Opcode::ADD:
        case Opcode::SUB:
        case Opcode::MUL:
        case Opcode::SDIV:
        case Opcode::SREM:
        case Opcode::AND:
        case Opcode::OR:
        case Opcode::XOR:
        case Opcode::SHL:
        case Opcode::LSHR:
        case Opcode::ASHR:
        case Opcode::ICMP:
        case Opcode::ZEXT:
        case Opcode::SEXT:
        case Opcode::TRUNC:
        case Opcode::PHI: return true;
        default: return false;
    }
}

bool has_result(Value* x) {
    return x->kind == ValueKind::INST && !x->name.empty();
}

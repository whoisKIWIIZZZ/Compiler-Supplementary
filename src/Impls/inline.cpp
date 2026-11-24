#include "headers/inline.h"

#include <map>
#include <set>
#include <vector>

#include "headers/ir_util.h"
using namespace std;

int function_size(Function* f) {
    int count = 0;
    for (BasicBlock* bb : f->blocks) {
        count += static_cast<int>(bb->insts.size());
    }
    return count;
}

map<Function*, vector<Function*>> call_graph(Module* m) {
    map<Function*, vector<Function*>> graph;
    for (Function* f : m->funcs) {
        if (f->is_declare) {
            continue;
        }
        for (BasicBlock* bb : f->blocks) {
            for (Value* inst : bb->insts) {
                if (inst->op == Opcode::CALL && inst->callee != nullptr) {
                    graph[f].push_back(inst->callee);
                }
            }
        }
    }
    return graph;
}

/* 沿调用图看 start 能不能走到 target; 用来排除递归与互递归的内联. */
bool can_reach(Function* start, Function* target, map<Function*, vector<Function*>>& graph) {
    set<Function*> seen;
    vector<Function*> stack;
    for (Function* next : graph[start]) {
        stack.push_back(next);
    }
    while (!stack.empty()) {
        Function* f = stack.back();
        stack.pop_back();
        if (f == target) {
            return true;
        }
        if (!seen.insert(f).second) {
            continue;
        }
        for (Function* next : graph[f]) {
            stack.push_back(next);
        }
    }
    return false;
}

// ---------------------------------------------------------------- 尾递归

bool tail_rewrite(Function* f) {
    if (has_alloca(f)) {
        return false;
    }

    vector<pair<Value*, Value*>> sites;  // (call, ret)
    for (BasicBlock* bb : f->blocks) {
        for (int i = 0; i + 1 < static_cast<int>(bb->insts.size()); ++i) {
            Value* call = bb->insts[i];
            Value* ret = bb->insts[i + 1];
            if (call->op != Opcode::CALL || call->callee != f) {
                continue;
            }
            if (ret->op != Opcode::RET || ret->parent != bb || terminator(bb) != ret) {
                continue;
            }
            if (call->ops.size() != f->args.size()) {
                continue;
            }
            if (call->type == IRType::VOID) {
                if (!ret->ops.empty()) {
                    continue;
                }
            } else {
                if (call->users.size() != 1 || ret->ops.size() != 1 || ret->ops[0] != call) {
                    continue;
                }
            }
            sites.push_back({call, ret});
        }
    }
    if (sites.empty()) {
        return false;
    }

    BasicBlock* entry = f->blocks[0];
    BasicBlock* pro = add_block(f, "tail.entry");
    f->blocks.pop_back();
    f->blocks.insert(f->blocks.begin(), pro);

    Value* enter = make_inst(Opcode::BR, IRType::VOID, f, "");
    enter->blocks.push_back(entry);
    append_inst(pro, enter);

    vector<Value*> phis;
    for (Value* arg : f->args) {
        Value* phi = make_inst(Opcode::PHI, IRType::I32, f, arg->name + ".tail");
        insert_phi(entry, phi);
        replace_uses(arg, phi);
        add_incoming(phi, arg, pro);
        phis.push_back(phi);
    }

    for (auto& site : sites) {
        Value* call = site.first;
        Value* ret = site.second;
        BasicBlock* from = call->parent;

        for (int i = 0; i < static_cast<int>(f->args.size()); ++i) {
            add_incoming(phis[i], call->ops[i], from);
        }

        erase_inst(ret);
        erase_inst(call);

        Value* back = make_inst(Opcode::BR, IRType::VOID, f, "");
        back->blocks.push_back(entry);
        append_inst(from, back);
    }
    return true;
}

bool eliminate_tails(Module* m) {
    bool changed = false;
    for (Function* f : m->funcs) {
        if (f->is_declare) {
            continue;
        }
        changed = tail_rewrite(f) || changed;
    }
    return changed;
}

// ---------------------------------------------------------------- 内联

bool has_return(Function* f) {
    for (BasicBlock* bb : f->blocks) {
        Value* term = terminator(bb);
        if (term != nullptr && term->op == Opcode::RET) {
            return true;
        }
    }
    return false;
}

bool in_loop(Function* f, BasicBlock* target) {
    if (f->blocks.empty()) {
        return false;
    }
    DomTree dt = build_dominators(f);
    vector<Loop> loops = find_loops(f, dt);
    for (Loop& loop : loops) {
        if (loop.block_set.count(target) != 0) {
            return true;
        }
    }
    return false;
}

bool inline_one(Function* f, Value* call) {
    Function* callee = call->callee;
    BasicBlock* from = call->parent;
    vector<Value*> args = call->ops;
    IRType ret_type = call->type;
    bool used = !call->users.empty();

    // 从调用点切开, 后半段搬到 continuation.
    int at = -1;
    for (int i = 0; i < static_cast<int>(from->insts.size()); ++i) {
        if (from->insts[i] == call) {
            at = i;
            break;
        }
    }
    if (at < 0) {
        return false;
    }

    BasicBlock* cont = add_block(f, callee->name + ".cont");
    vector<Value*> tail(from->insts.begin() + at + 1, from->insts.end());
    from->insts.resize(at + 1);
    for (Value* inst : tail) {
        inst->parent = cont;
        cont->insts.push_back(inst);
    }
    for (BasicBlock* succ : successors(cont)) {
        rename_phi(succ, from, cont);
    }

    map<Value*, Value*> external;
    for (size_t i = 0; i < callee->args.size() && i < args.size(); ++i) {
        external[callee->args[i]] = args[i];
    }
    CloneMap cm = clone_blocks(f, callee->blocks, callee->name + ".", external, false);
    BasicBlock* cloned_entry = cm.blocks[callee->blocks[0]];

    vector<pair<Value*, BasicBlock*>> returns;  // (返回值, 返回块); void 时返回 nullptr
    for (BasicBlock* src : callee->blocks) {
        BasicBlock* copy = cm.blocks[src];
        Value* ret = terminator(copy);
        if (ret == nullptr || ret->op != Opcode::RET) {
            continue;
        }
        Value* value = ret->ops.empty() ? nullptr : ret->ops[0];
        returns.push_back({value, copy});

        for (Value* op : ret->ops) {
            remove_user(op, ret);
        }
        ret->ops.clear();
        ret->op = Opcode::BR;
        ret->blocks.push_back(cont);
    }

    if (ret_type != IRType::VOID && used) {
        Value* phi = make_inst(Opcode::PHI, ret_type, f, callee->name + ".ret");
        insert_phi(cont, phi);
        for (auto& item : returns) {
            add_incoming(phi, item.first, item.second);
        }
        replace_uses(call, phi);
    }

    erase_inst(call);

    Value* branch = make_inst(Opcode::BR, IRType::VOID, f, "");
    branch->blocks.push_back(cloned_entry);
    append_inst(from, branch);
    return true;
}

bool inline_calls(Module* m) {
    bool changed_any = false;
    int budget = 4000;

    for (int round = 0; round < 8; ++round) {
        bool changed = false;
        map<Function*, vector<Function*>> graph = call_graph(m);

        for (Function* f : m->funcs) {
            if (f->is_declare) {
                continue;
            }
            vector<Value*> calls;
            for (BasicBlock* bb : f->blocks) {
                for (Value* inst : bb->insts) {
                    if (inst->op == Opcode::CALL) {
                        calls.push_back(inst);
                    }
                }
            }

            for (Value* call : calls) {
                if (call->parent == nullptr || call->callee == nullptr) {
                    continue;
                }
                Function* callee = call->callee;
                if (callee->is_declare || callee->blocks.empty() || has_alloca(callee) ||
                    !has_return(callee)) {
                    continue;
                }
                bool cycle = can_reach(callee, f, graph) || can_reach(callee, callee, graph);
                if (callee == f || cycle) {
                    continue;
                }
                int size = function_size(callee);
                if (size > 120) {
                    continue;
                }
                if (size > 60 && !in_loop(f, call->parent)) {
                    continue;
                }
                if (budget < size) {
                    continue;
                }
                if (inline_one(f, call)) {
                    budget -= size;
                    changed = true;
                    changed_any = true;
                }
            }
        }

        if (!changed) {
            break;
        }
    }
    return changed_any;
}

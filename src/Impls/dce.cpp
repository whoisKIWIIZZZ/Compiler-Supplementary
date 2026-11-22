#include "headers/dce.h"

#include <map>
#include <vector>

#include "headers/ir_builder.h"
using namespace std;

// ---------------------------------------------------------------- 不可达块

/* 删掉从入口走不到的基本块. 先把块里每条指令从操作数的 users 里摘掉, 再把块移出函数.
   alloca 都在入口块, 所以可达块不会用到不可达块里定义的值. */
void remove_unreachable(Function* f) {
    // 从入口块出发沿后继做一遍搜索.
    map<BasicBlock*, bool> reached;
    vector<BasicBlock*> stack = {f->blocks[0]};
    reached[f->blocks[0]] = true;
    while (!stack.empty()) {
        BasicBlock* bb = stack.back();
        stack.pop_back();
        for (BasicBlock* s : successors(bb)) {
            if (!reached[s]) {
                reached[s] = true;
                stack.push_back(s);
            }
        }
    }

    vector<BasicBlock*> kept;
    for (BasicBlock* bb : f->blocks) {
        if (reached[bb]) {
            kept.push_back(bb);
            continue;
        }
        // 不可达: 逐条删除指令, 维护好 users.
        vector<Value*> insts = bb->insts;
        for (Value* x : insts) {
            erase_inst(x);
        }
    }
    f->blocks = kept;
}

// ---------------------------------------------------------------- 后必经与控制依赖

/* 一个函数的控制流信息. 块用下标表示, 下标 n (块数) 是虚拟出口, 所有 ret 块都连到它. */
struct FlowInfo {
    int n = 0;
    map<BasicBlock*, int> index;
    vector<vector<int>> succs;     // 含虚拟出口
    vector<bool> reaches;          // 能否走到某个 ret
    vector<int> ipdom;             // 直接后必经; 走不到出口的块为 -1
    vector<vector<int>> deps;      // deps[x]: x 控制依赖于哪些块的条件跳转
};

/*  计算后必经树与控制依赖

    输入: f 为不含不可达块的函数.
    过程:
      · 建后继表, ret 块的后继是虚拟出口; 从虚拟出口沿前驱反向搜索得到 reaches.
      · 后必经集合用迭代数据流: pdom(n) = {n} ∪ 各后继 pdom 的交, 只在 reaches 的块上算.
      · 直接后必经是严格后必经里集合恰好小一个元素的那个.
      · 控制依赖按 Cooper 等人求支配边界的方法在反向图上做: 对有两个后继的块 b,
        从每个后继沿 ipdom 往上走到 ipdom(b) 为止, 途经的块都控制依赖于 b.
    输出: 填好的 FlowInfo. */
FlowInfo analyze_flow(Function* f) {
    FlowInfo fi;
    int n = static_cast<int>(f->blocks.size());
    fi.n = n;
    for (int i = 0; i < n; ++i) {
        fi.index[f->blocks[i]] = i;
    }

    // 后继表.
    fi.succs.assign(n + 1, {});
    vector<vector<int>> preds(n + 1);
    for (int i = 0; i < n; ++i) {
        BasicBlock* bb = f->blocks[i];
        Value* t = terminator(bb);
        if (t != nullptr && t->op == Opcode::RET) {
            fi.succs[i].push_back(n);
        }
        for (BasicBlock* s : successors(bb)) {
            fi.succs[i].push_back(fi.index[s]);
        }
        for (int s : fi.succs[i]) {
            preds[s].push_back(i);
        }
    }

    // 哪些块能走到出口.
    fi.reaches.assign(n + 1, false);
    fi.reaches[n] = true;
    vector<int> stack = {n};
    while (!stack.empty()) {
        int x = stack.back();
        stack.pop_back();
        for (int p : preds[x]) {
            if (!fi.reaches[p]) {
                fi.reaches[p] = true;
                stack.push_back(p);
            }
        }
    }

    // 后必经集合, 初值为全集 (只含能走到出口的块), 出口只后必经自己.
    vector<vector<bool>> pdom(n + 1, vector<bool>(n + 1, false));
    for (int i = 0; i <= n; ++i) {
        if (!fi.reaches[i]) {
            continue;
        }
        for (int j = 0; j <= n; ++j) {
            pdom[i][j] = fi.reaches[j];
        }
    }
    pdom[n].assign(n + 1, false);
    pdom[n][n] = true;

    bool changed = true;
    while (changed) {
        changed = false;
        for (int i = n - 1; i >= 0; --i) {
            if (!fi.reaches[i]) {
                continue;
            }
            vector<bool> meet(n + 1, true);
            for (int s : fi.succs[i]) {
                if (!fi.reaches[s]) {
                    continue;
                }
                for (int j = 0; j <= n; ++j) {
                    meet[j] = meet[j] && pdom[s][j];
                }
            }
            meet[i] = true;
            if (meet != pdom[i]) {
                pdom[i] = meet;
                changed = true;
            }
        }
    }

    // 直接后必经: 严格后必经中集合大小恰好少 1 的那个.
    vector<int> size(n + 1, 0);
    for (int i = 0; i <= n; ++i) {
        for (int j = 0; j <= n; ++j) {
            if (pdom[i][j]) {
                size[i] += 1;
            }
        }
    }
    fi.ipdom.assign(n + 1, -1);
    for (int i = 0; i < n; ++i) {
        if (!fi.reaches[i]) {
            continue;
        }
        for (int d = 0; d <= n; ++d) {
            if (d != i && pdom[i][d] && size[d] == size[i] - 1) {
                fi.ipdom[i] = d;
                break;
            }
        }
    }

    // 控制依赖.
    fi.deps.assign(n + 1, {});
    for (int b = 0; b < n; ++b) {
        if (!fi.reaches[b] || fi.succs[b].size() < 2) {
            continue;
        }
        for (int s : fi.succs[b]) {
            int runner = s;
            while (runner != -1 && runner != fi.ipdom[b] && runner != n) {
                fi.deps[runner].push_back(b);
                runner = fi.ipdom[runner];
            }
        }
    }
    return fi;
}

// ---------------------------------------------------------------- ADCE

/* 标记阶段的状态. */
struct LiveMarks {
    map<Value*, bool> live;
    vector<bool> live_block;
    vector<Value*> worklist;
};

/* 把 v 标成活的并放进工作表. 常量与形参不是指令, 不用标. */
void mark_value(LiveMarks& lm, Value* v) {
    if (v == nullptr || v->kind != ValueKind::INST) {
        return;
    }
    if (lm.live[v]) {
        return;
    }
    lm.live[v] = true;
    lm.worklist.push_back(v);
}

/*  沿依赖传播活性, 直到工作表为空

    一条活指令 I 让下列东西也变活:
      · I 的每个操作数的定义 (store 的地址就是 alloca, 一并保留).
      · I 是 load 时, 所有写同一个 alloca 的 store (不区分先后, 保守但正确).
      · I 所在块第一次变活时, 该块控制依赖的每个条件跳转. */
void propagate_live(LiveMarks& lm, const FlowInfo& fi, Function* f) {
    while (!lm.worklist.empty()) {
        Value* x = lm.worklist.back();
        lm.worklist.pop_back();

        int b = fi.index.at(x->parent);
        if (!lm.live_block[b]) {
            lm.live_block[b] = true;
            for (int c : fi.deps[b]) {
                mark_value(lm, terminator(f->blocks[c]));
            }
        }

        for (Value* op : x->ops) {
            mark_value(lm, op);
        }

        if (x->op == Opcode::LOAD) {
            Value* addr = x->ops[0];
            for (Value* u : addr->users) {
                if (u->op == Opcode::STORE && u->ops[1] == addr) {
                    mark_value(lm, u);
                }
            }
        }
    }
}

/* 从块 b 沿直接后必经往上找第一个活块; 一路都不活时返回 -1. */
int live_postdom(const FlowInfo& fi, const LiveMarks& lm, int b) {
    int d = fi.ipdom[b];
    while (d != -1 && d != fi.n && !lm.live_block[d]) {
        d = fi.ipdom[d];
    }
    if (d == -1 || d == fi.n) {
        return -1;
    }
    return d;
}

/*  一个函数的激进死代码消除

    输入: f 为不含不可达块的函数.
    过程:
      · 根: ret、call (可能有 I/O), 以及走不到出口的块的终结指令, 和有后继走不到出口的
        块的终结指令. 后两类保证可能不终止的循环不会被删掉.
      · 从根出发 propagate_live 标记.
      · 未标记的条件跳转改为 br 到最近的活后必经块; 找不到时把它也标活再传播一轮.
      · 删除其余未标记的非终结指令. 无条件 br 一律保留.
    输出: 无返回值, f 原地修改, 改写后可能出现新的不可达块, 由调用方清理. */
void eliminate_dead(Function* f) {
    FlowInfo fi = analyze_flow(f);
    LiveMarks lm;
    lm.live_block.assign(fi.n + 1, false);

    // 根.
    for (int b = 0; b < fi.n; ++b) {
        BasicBlock* bb = f->blocks[b];
        for (Value* x : bb->insts) {
            if (x->op == Opcode::RET || x->op == Opcode::CALL) {
                mark_value(lm, x);
            }
        }

        bool keeps_branch = !fi.reaches[b];
        for (int s : fi.succs[b]) {
            if (!fi.reaches[s]) {
                keeps_branch = true;
            }
        }
        if (keeps_branch) {
            mark_value(lm, terminator(bb));
        }
    }

    // 传播; 死条件跳转若找不到活的后必经块, 就保留它再传播, 直到不再变化.
    vector<int> redirect(fi.n, -1);
    bool changed = true;
    while (changed) {
        propagate_live(lm, fi, f);
        changed = false;
        for (int b = 0; b < fi.n; ++b) {
            Value* t = terminator(f->blocks[b]);
            if (t->op != Opcode::CONDBR || lm.live[t]) {
                continue;
            }
            redirect[b] = live_postdom(fi, lm, b);
            if (redirect[b] == -1) {
                mark_value(lm, t);
                changed = true;
            }
        }
    }

    // 改写死条件跳转.
    IRBuilder builder;
    builder.func = f;
    for (int b = 0; b < fi.n; ++b) {
        BasicBlock* bb = f->blocks[b];
        Value* t = terminator(bb);
        if (t->op != Opcode::CONDBR || lm.live[t]) {
            continue;
        }
        erase_inst(t);
        builder.setBlock(bb);
        builder.br(f->blocks[redirect[b]]);
    }

    // 删除未标记的非终结指令.
    for (BasicBlock* bb : f->blocks) {
        vector<Value*> insts = bb->insts;
        for (Value* x : insts) {
            if (is_terminator(x) || lm.live[x]) {
                continue;
            }
            erase_inst(x);
        }
    }
}

void run_dce(Module* m) {
    for (Function* f : m->funcs) {
        if (f->is_declare || f->blocks.empty()) {
            continue;
        }
        remove_unreachable(f);
        eliminate_dead(f);
        remove_unreachable(f);
    }
}

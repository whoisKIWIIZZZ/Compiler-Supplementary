/*  SSA 构造与优化共用的工具: 支配树, 指令插入, phi 与 CFG 维护. 沿用自 ToyC 编译器. */
#pragma once

#include <map>
#include <set>
#include <vector>

#include "ir.h"
using namespace std;

/* 支配树. 入口块的 idom 指向自己; 支配关系用先序区间 dfs_in / dfs_out 判断. */
struct DomTree {
    map<BasicBlock*, BasicBlock*> idom;
    map<BasicBlock*, vector<BasicBlock*>> children;
    map<BasicBlock*, int> dfs_in;
    map<BasicBlock*, int> dfs_out;
    vector<BasicBlock*> order;  // 先序遍历, 入口在前
};

/*  求支配树. 算法是 Cooper, Harvey, Kennedy 的迭代法:
    按逆后序反复求前驱 idom 的最近公共祖先, 直到不再变化. */
DomTree build_dominators(Function* f);
bool dominates(const DomTree& dt, BasicBlock* a, BasicBlock* b);

void insert_before(BasicBlock* bb, Value* pos, Value* inst);
void insert_phi(BasicBlock* bb, Value* phi);
void append_inst(BasicBlock* bb, Value* inst);

void add_incoming(Value* phi, Value* value, BasicBlock* from);
void remove_incoming(Value* phi, int index);

/* 从 succ 的所有 phi 里删掉来自 pred 的入边. */
void drop_edge(BasicBlock* succ, BasicBlock* pred);

/* 把只有一个来源值的 phi 换成那个值. */
void simplify_phis(BasicBlock* bb);

/* 删掉不可达的基本块, 同时修正 phi 和 merge / follow 标记. 返回是否删过. */
bool prune_blocks(Function* f);

/*  第五部分内部共用的小工具: 支配树, 自然循环, phi 维护, 指令插入与区域克隆.
    这些函数不对外暴露, 只在 src/Impls/ 下的各个优化 pass 之间共用. */
#pragma once

#include <map>
#include <set>
#include <string>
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

/* 一个自然循环. blocks 含 header; block_set 用于 O(log n) 判断块在不在循环里. */
struct Loop {
    BasicBlock* header = nullptr;
    vector<BasicBlock*> blocks;
    set<BasicBlock*> block_set;
};

/* 一个区域克隆的映射: 源块 -> 新块, 源指令 -> 新指令. */
struct CloneMap {
    map<BasicBlock*, BasicBlock*> blocks;
    map<Value*, Value*> values;
};

DomTree build_dominators(Function* f);
bool dominates(const DomTree& dt, BasicBlock* a, BasicBlock* b);

/* 由回边求自然循环, 按块数从小到大排好, 保证内层循环先处理. */
vector<Loop> find_loops(Function* f, const DomTree& dt);

/* 给每个需要预头的循环插入预头. 返回是否插过新块. */
bool ensure_preheaders(Function* f);
/* 在已插好预头的 CFG 里取循环的预头; 找不到返回 nullptr. */
BasicBlock* loop_preheader(const Loop& loop);

/* 新建一条还没有挂到块上的指令. 有结果的指令自动分配名字. */
Value* make_inst(Opcode op, IRType type, Function* f, const string& hint);
Value* make_const(IRType type, long long value);
void insert_before(BasicBlock* bb, Value* pos, Value* inst);
void insert_phi(BasicBlock* bb, Value* phi);
void append_inst(BasicBlock* bb, Value* inst);

/* ---------------------------------------------------------------- phi 维护 */

void add_incoming(Value* phi, Value* value, BasicBlock* from);
void remove_incoming(Value* phi, int index);
/* 从 succ 的所有 phi 里删掉来自 pred 的入边, 然后化简这些 phi. */
void drop_phi(BasicBlock* succ, BasicBlock* pred);
/* 把 succ 的 phi 里来源为 old_pred 的入边改标成 new_pred, 不改值. */
void rename_phi(BasicBlock* succ, BasicBlock* old_pred, BasicBlock* new_pred);
/* 删掉来源已经不是前驱的入边; 只剩一个来源或所有来源同值时把 phi 换掉. */
void simplify_phis(BasicBlock* bb);

/* ---------------------------------------------------------------- CFG 维护 */

/* 把 bb 的终结指令里目标为 from 的边改成 to, 不碰 phi. */
void retarget_edge(BasicBlock* bb, BasicBlock* from, BasicBlock* to);
/* 删除一个基本块: 先清掉它在后继 phi 里的入边, 再删块内指令. */
void erase_block(Function* f, BasicBlock* bb);

/*  克隆一组基本块到 dst 末尾

    输入:
      · region: 要克隆的块, 必须属于同一个函数.
      · prefix: 新值和新块名字的前缀.
      · external: 区域外操作数的替换表 (内联时把形参映射成实参).
      · link_exits: 区域的出边指向区域外时, 是否给目标块的 phi 补上新前驱的入边.
    输出: 源块/源指令到新块/新指令的映射.
    常量会在克隆里各建一份, 避免跨函数共享 users. */
CloneMap clone_blocks(Function* dst, const vector<BasicBlock*>& region, const string& prefix,
                      const map<Value*, Value*>& external, bool link_exits);

bool has_alloca(Function* f);
bool is_pure(Value* x);
bool has_result(Value* x);

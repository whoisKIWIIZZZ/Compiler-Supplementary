#include "headers/opt.h"

#include "headers/cfg_opt.h"
#include "headers/const_opt.h"
#include "headers/cse.h"
#include "headers/dce.h"
#include "headers/inline.h"
#include "headers/licm.h"
#include "headers/mem2reg.h"
#include "headers/strength.h"
#include "headers/unswitch.h"
using namespace std;

/* 单个函数的一轮函数内优化. 返回这一轮是否有改动. */
bool optimize_function(Function* f) {
    bool changed = false;
    changed = fold_constants(f) || changed;
    changed = simplify_cfg(f) || changed;
    changed = run_cse(f) || changed;
    changed = run_dce(f) || changed;
    changed = run_licm(f) || changed;
    changed = unswitch_loops(f) || changed;
    changed = strength_reduce(f) || changed;
    changed = fold_constants(f) || changed;
    changed = simplify_cfg(f) || changed;
    changed = run_dce(f) || changed;
    return changed;
}

void optimize_module(Module* m) {
    // mem2reg 必须最先做: 后面的 CSE / LICM / 强度削减都按 SSA 值工作.
    for (Function* f : m->funcs) {
        if (f->is_declare) {
            continue;
        }
        simplify_cfg(f);
        mem2reg(f);
        simplify_cfg(f);
        fold_constants(f);
        run_dce(f);
        simplify_cfg(f);
    }

    // 递归先变成循环, 短函数随后展开, 把调用边界从后续优化中消除.
    eliminate_tails(m);
    inline_calls(m);

    for (int round = 0; round < 12; ++round) {
        bool changed = false;
        for (Function* f : m->funcs) {
            if (f->is_declare) {
                continue;
            }
            changed = optimize_function(f) || changed;
        }
        if (!changed) {
            break;
        }
    }

    // 收尾: 把最后一轮传播 / 外提留下的死代码清掉.
    for (Function* f : m->funcs) {
        if (f->is_declare) {
            continue;
        }
        fold_constants(f);
        simplify_cfg(f);
        run_dce(f);
    }
}

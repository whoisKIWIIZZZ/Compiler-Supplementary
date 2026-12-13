#include "headers/opt.h"

#include "headers/algebra.h"
#include "headers/cse.h"
#include "headers/dce.h"
#include "headers/shape_rules.h"
using namespace std;

size_t count_insts(const Function* f) {
    size_t count = 0;
    for (const BasicBlock* bb : f->blocks) {
        count += bb->insts.size();
    }
    return count;
}

/* 化简依赖最新的形状, 所以每轮开头都重新分析一次. */
void optimize_function(Function* f) {
    for (int round = 0; round < 50; ++round) {
        refresh_shapes(f);
        bool changed = simplify_algebra(f);
        changed = fold_branches(f) || changed;
        changed = run_cse(f) || changed;
        changed = run_dce(f) || changed;
        if (!changed) {
            changed = reorder_chains(f);
        }
        if (!changed) {
            break;
        }
    }
    run_dce(f);
    refresh_shapes(f);
}

void optimize_module(Module* m, ostream* stats) {
    for (Function* f : m->funcs) {
        const size_t before = count_insts(f);
        const Poly cost = matmul_cost(f);
        optimize_function(f);
        if (stats != nullptr) {
            *stats << "; @" << f->name << ": 指令 " << before << " -> " << count_insts(f);
            *stats << ", 矩阵乘乘加次数 " << format_poly(cost) << " -> "
                   << format_poly(matmul_cost(f)) << '\n';
        }
    }
}

#include "headers/codegen.h"
#include "headers/todo.h"
using namespace std;

/*  -asm 的总入口: 把 ir.h 的 Module 按流水线变成汇编文本.

    输入:
      · m: 第三部分产出的 IR 模块, 可以带 phi.
      · optimize: -opt 标志. true 时启用两轮窥孔与线性扫描寄存器分配,
        false 时用 SpillAll 基线.
      · out: 汇编文本的输出流.
    过程:
      · select_instructions  IR -> MirModule, 此时指令里还全是虚拟寄存器.
      · 逐函数跑 -opt 流水线: 窥孔 -> 寄存器分配 -> 栈帧落地 -> 再窥孔.
    输出: 无返回值. 汇编文本写入 out. */
void generate_assembly(const Module& m, bool optimize, ostream& out) {
    // IR -> MIR, 此时还全部是虚拟寄存器.
    unique_ptr<MirModule> mm = select_instructions(m);

    for (unique_ptr<MirFunction>& f : mm->functions) {
        if (optimize) {
            run_peephole(*f, /*before_regalloc=*/true);
        }
        allocate_registers(*f, optimize ? RegAllocKind::LinearScan : RegAllocKind::SpillAll);
        lower_frame(*f);
        if (optimize) {
            run_peephole(*f, /*before_regalloc=*/false);
        }
    }

    print_assembly(*mm, out);
}

// ---------------------------------------------------------------- 第四、六部分正文

/*  接口先定好, 实现还没写. 占位抛出 NotImplemented, 由 main 转成退出码 4. */

unique_ptr<MirModule> select_instructions(const Module& m) {
    (void)m;
    TODO("select_instructions (part 4, codegen/codegen.cpp)");
}

void allocate_registers(MirFunction& f, RegAllocKind kind) {
    (void)f;
    (void)kind;
    TODO("allocate_registers (part 4, codegen/codegen.cpp)");
}

void lower_frame(MirFunction& f) {
    (void)f;
    TODO("lower_frame (part 4, codegen/codegen.cpp)");
}

void run_peephole(MirFunction& f, bool before_regalloc) {
    (void)f;
    (void)before_regalloc;
    TODO("run_peephole (part 6, codegen/codegen.cpp)");
}

void print_assembly(const MirModule& m, ostream& out) {
    (void)m;
    (void)out;
    TODO("print_assembly (part 4, codegen/codegen.cpp)");
}

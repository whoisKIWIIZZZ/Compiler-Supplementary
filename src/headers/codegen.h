#pragma once

#include <memory>
#include <ostream>

#include "headers/mir.h"
#include "headers/ir.h"

using namespace std;

// 入参是 ir.h 的 Module (第三部分 IR), 返回 mir.h 的 MirModule.
// 第四部分. IR -> MIR (虚拟寄存器).
//   * 输入可以带 phi (经过 mem2reg) 也可以不带: phi 在这里消除 (并行拷贝 + 必要时拆关键边).
//   * IR 的每个 alloca -> 一个 StackSlot; load/store alloca -> LW/SW Slot.
//   * 调用: 前 8 个实参放 a0-a7, 其余写 call 栈参数区; 返回值从 a0 取出后立刻 MV 到虚拟寄存器.
//   * 形参: 入口块开头从 a0-a7 (及调用者栈参数区) MV 到虚拟寄存器.
//   * 只用 ADDW/SUBW/MULW/DIVW/REMW 等 32 位指令做 i32 运算.
unique_ptr<MirModule> select_instructions(const Module& m);

enum class RegAllocKind {
    SpillAll,    // 第四部分基线: 每个虚拟寄存器一个栈槽, 用 t0-t2 中转. 简单、一定正确.
    LinearScan,  // 第六部分: 线性扫描 (或换成图着色, 接口不变)
};

// 寄存器分配: 结束后函数里不再有虚拟寄存器, 并填好 used_callee_saved.
void allocate_registers(MirFunction& f, RegAllocKind kind);

// 第四部分. 计算栈帧 (16 字节对齐), 把 Slot 操作数换成 Mem(sp, 偏移),
// 插入序言 / 尾声 (保存 ra 与 used_callee_saved), 处理超出 12 位的立即数.
void lower_frame(MirFunction& f);

// 第六部分. 窥孔优化. before_regalloc=true 时在虚拟寄存器上跑, 否则在物理寄存器上跑.
void run_peephole(MirFunction& f, bool before_regalloc);

//  RV64GC
void print_assembly(const MirModule& m, ostream& out);

// main.cpp. 入参是 ir.h 的 Module.
void generate_assembly(const Module& m, bool optimize, ostream& out);



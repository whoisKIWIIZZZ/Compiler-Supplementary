// 接口 ④: 机器层 IR (MIR). 第四、六部分共用.   负责人: 后端 (C), 优化 (D) 参与评审
//
// 为什么不直接输出汇编文本: 第六部分要在指令列表上做寄存器分配和窥孔优化,
// 所以指令选择先产出 "使用虚拟寄存器的 RISC-V 指令列表", 后续各步原地修改它,
// 最后才由 asm_printer 变成文本.
//
// 流水线 (见 codegen.h):
//   select_instructions  IR -> MIR, 只用虚拟寄存器 + 少数固定物理寄存器 (a0-a7, ra, sp)
//   [peephole 第一轮]     -opt 时, 虚拟寄存器上
//   allocate_registers   虚拟寄存器 -> 物理寄存器或栈槽 (插入 spill/reload)
//   lower_frame          算栈帧, 栈槽 -> sp/s0 偏移, 插入序言尾声
//   [peephole 第二轮]     -opt 时, 物理寄存器上
//   print_assembly
#pragma once

#include <cstdint>
#include <list>
#include <memory>
#include <ostream>
#include <set>
#include <string>
#include <vector>

using namespace std;


// 物理寄存器编号 = RISC-V 的 x 编号.
enum PhysReg : unsigned int {
    ZERO = 0, RA = 1, SP = 2, GP = 3, TP = 4,
    T0 = 5, T1 = 6, T2 = 7,
    S0 = 8, S1 = 9,
    A0 = 10, A1, A2, A3, A4, A5, A6, A7,
    S2 = 18, S3, S4, S5, S6, S7, S8, S9, S10, S11,
    T3 = 28, T4, T5, T6,
};
inline constexpr unsigned int kNumPhysRegs = 32;

// 寄存器: id < 32 是物理寄存器, id >= 32 是虚拟寄存器 (由 MirFunction::new_vreg 分配).
struct Reg {
    unsigned int id = ZERO;
    bool is_virtual() const { return id >= kNumPhysRegs; }
    bool is_physical() const { return id < kNumPhysRegs; }
    friend bool operator==(Reg a, Reg b) { return a.id == b.id; }
    friend bool operator!=(Reg a, Reg b) { return a.id != b.id; }
};

const char* phys_reg_name(unsigned int id);  // 5 -> "t0"

// 寄存器分配可以使用的寄存器, 以及调用约定.
//   t0-t2 保留给 spill/reload 和大立即数做 scratch, 不参与分配 (基线后端也靠它们).
bool is_caller_saved(unsigned int id);  // t*, a*, ra
bool is_callee_saved(unsigned int id);  // s0-s11

// ---------------------------------------------------------------- 指令

enum class MirOpcode {
    // R 型, rd, rs1, rs2
    ADD, ADDW, SUB, SUBW, MUL, MULW, DIV, DIVW, REM, REMW, AND, OR, XOR, SLT, SLTU, SGT,
    // I 型, rd, rs1, imm (imm 必须在 [-2048, 2047])
    ADDI, ADDIW, XORI, ANDI, ORI, SLTI, SLLI, SRLI, SRAI, SLLIW, SRLIW, SRAIW,
    // 伪指令
    LI,      // rd, imm
    MV,      // rd, rs
    SEQZ,    // rd, rs
    SNEZ,    // rd, rs
    NEG,     // rd, rs  (negw 语义, 由 printer 打成 negw)
    // 访存: rd/rs2, 内存操作数 (见 Operand::Mem / Operand::Slot)
    LW, SW, LD, SD,
    // 控制流
    BEQ, BNE, BLT, BGE, BGT, BLE,  // rs1, rs2, label
    J,       // label
    CALL,    // 函数符号. 隐含 def a0 与所有 caller-saved, use 参数寄存器 (见 Instr::num_args)
    RET,     // 隐含 use a0 (int 函数) 与 ra
};

struct Operand {
    enum class Kind { Reg, Imm, Label, Symbol, Mem, Slot };
    Kind kind = Kind::Imm;
    Reg reg;               // Reg: 寄存器;  Mem: 基址寄存器
    int64_t imm = 0;  // Imm: 立即数;  Mem / Slot: 偏移
    int slot = -1;         // Slot: MirFunction::stack_slots 的下标, lower_frame 后变成 Mem(sp/s0, 偏移)
    string name;      // Label: 目标块的 Block::label;  Symbol: 函数名

    static Operand make_reg(Reg r) { Operand o; o.kind = Kind::Reg; o.reg = r; return o; }
    static Operand make_imm(int64_t v) { Operand o; o.kind = Kind::Imm; o.imm = v; return o; }
    static Operand make_label(string l) { Operand o; o.kind = Kind::Label; o.name = std::move(l); return o; }
    static Operand make_symbol(string s) { Operand o; o.kind = Kind::Symbol; o.name = std::move(s); return o; }
    static Operand make_mem(Reg base, int64_t off) { Operand o; o.kind = Kind::Mem; o.reg = base; o.imm = off; return o; }
    static Operand make_slot(int slot, int64_t off = 0) { Operand o; o.kind = Kind::Slot; o.slot = slot; o.imm = off; return o; }
};

struct Instr {
    MirOpcode op;
    vector<Operand> ops;  // 按汇编书写顺序: 有目的寄存器时 ops[0] 是 rd
    int num_args = 0;          // 仅 CALL: 用了几个参数寄存器 a0..a(n-1)
    string comment;       // 可选, 打印成 "# ..." 方便调试

    // 寄存器分配 / 活跃分析用: 这条指令定义 / 使用了哪些寄存器 (含 CALL/RET 的隐含部分).
    vector<Reg> defs() const;
    vector<Reg> uses() const;
    bool is_terminator() const;  // 分支、J、RET
};

/* op 的 ops[0] 是否为目的寄存器: 运算、伪指令与 load 是; store、分支、J、CALL、RET 不是. */
bool has_dest(MirOpcode op);

// ---------------------------------------------------------------- 块 / 函数 / 模块

struct Block {
    string label;          // 例 ".Lmain.while.cond"; 入口块的 label 等于函数名
    list<Instr> instrs;
    vector<Block*> succs;  // 指令选择时填好, 活跃分析用
    vector<Block*> preds;
};

// 一个栈槽: 来自 IR 的 alloca, 或寄存器分配的 spill.
struct StackSlot {
    int size = 4;
    int align = 4;
    int64_t offset = 0;  // lower_frame 填: 相对 sp 的偏移
};

struct MirFunction {
    string name;
    list<Block> blocks;  // 第一个是入口块
    int num_params = 0;

    vector<StackSlot> stack_slots;
    int max_call_stack_args = 0;  // 本函数里 call 的第 9 个及以后参数需要的 8 字节槽数
    bool has_call = false;        // 非叶函数要保存 ra

    // 寄存器分配后填: 实际用到的 callee-saved 寄存器, lower_frame 据此保存恢复.
    vector<unsigned int> used_callee_saved;

    // 强度削减产生的 i64 中间值; 这些虚拟寄存器的栈槽要按 8 字节存取.
    set<unsigned int> wide_regs;

    unsigned int next_vreg = kNumPhysRegs;
    Reg new_vreg() { return Reg{next_vreg++}; }
    int new_slot(int size = 4, int align = 4) {
        stack_slots.push_back({size, align, 0});
        return static_cast<int>(stack_slots.size()) - 1;
    }
};

struct MirModule {
    vector<unique_ptr<MirFunction>> functions;
};


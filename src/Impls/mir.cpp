#include "headers/mir.h"
using namespace std;

const char* phys_reg_name(unsigned int id) {
    static const char* const kNames[kNumPhysRegs] = {
        "zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0",
        "a1",   "a2", "a3", "a4", "a5", "a6", "a7", "s2", "s3", "s4", "s5",
        "s6",   "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6",
    };
    return id < kNumPhysRegs ? kNames[id] : "<vreg>";
}

bool is_caller_saved(unsigned int id) {
    return id == RA || (id >= T0 && id <= T2) || (id >= A0 && id <= A7) || (id >= T3 && id <= T6);
}

bool is_callee_saved(unsigned int id) {
    return id == S0 || id == S1 || (id >= S2 && id <= S11);
}

bool has_dest(MirOpcode op) {
    switch (op) {
        case MirOpcode::SW:
        case MirOpcode::SD:
        case MirOpcode::BEQ:
        case MirOpcode::BNE:
        case MirOpcode::BLT:
        case MirOpcode::BGE:
        case MirOpcode::BGT:
        case MirOpcode::BLE:
        case MirOpcode::J:
        case MirOpcode::CALL:
        case MirOpcode::RET: return false;
        default: return true;
    }
}

vector<Reg> Instr::defs() const {
    vector<Reg> result;

    // CALL 之后所有 caller-saved 寄存器的值都不能再信, 一律算作被定义.
    if (op == MirOpcode::CALL) {
        for (unsigned int id = 0; id < kNumPhysRegs; ++id) {
            if (is_caller_saved(id)) {
                result.push_back(Reg{id});
            }
        }
        return result;
    }

    if (has_dest(op) && !ops.empty() && ops[0].kind == Operand::Kind::Reg) {
        result.push_back(ops[0].reg);
    }
    return result;
}

vector<Reg> Instr::uses() const {
    vector<Reg> result;

    // CALL 读参数寄存器 a0..a(num_args-1), 栈上的参数在调用前已经写好.
    if (op == MirOpcode::CALL) {
        int count = num_args < 8 ? num_args : 8;
        for (int i = 0; i < count; ++i) {
            result.push_back(Reg{A0 + static_cast<unsigned int>(i)});
        }
        return result;
    }

    // RET 读返回值 a0 与返回地址 ra.
    if (op == MirOpcode::RET) {
        result.push_back(Reg{A0});
        result.push_back(Reg{RA});
        return result;
    }

    // 其余指令: 除目的寄存器外的寄存器操作数, 加上内存操作数的基址.
    size_t first = has_dest(op) ? 1 : 0;
    for (size_t i = 0; i < ops.size(); ++i) {
        const Operand& o = ops[i];
        if (o.kind == Operand::Kind::Mem) {
            result.push_back(o.reg);
        } else if (o.kind == Operand::Kind::Reg && i >= first) {
            result.push_back(o.reg);
        }
    }
    return result;
}

bool Instr::is_terminator() const {
    switch (op) {
        case MirOpcode::BEQ: case MirOpcode::BNE: case MirOpcode::BLT: case MirOpcode::BGE:
        case MirOpcode::BGT: case MirOpcode::BLE: case MirOpcode::J: case MirOpcode::RET:
            return true;
        default:
            return false;
    }
}


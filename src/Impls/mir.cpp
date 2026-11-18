#include "headers/mir.h"
#include "headers/todo.h"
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

vector<Reg> Instr::defs() const { TODO("mir::Instr::defs (part 4, codegen/mir.cpp)"); }
vector<Reg> Instr::uses() const { TODO("mir::Instr::uses (part 4, codegen/mir.cpp)"); }
bool Instr::is_terminator() const {
    switch (op) {
        case MirOpcode::BEQ: case MirOpcode::BNE: case MirOpcode::BLT: case MirOpcode::BGE:
        case MirOpcode::BGT: case MirOpcode::BLE: case MirOpcode::J: case MirOpcode::RET:
            return true;
        default:
            return false;
    }
}


#include "headers/const_opt.h"

#include <climits>
#include <cstdint>
#include <vector>

#include "headers/ir_util.h"
using namespace std;

int fold_i32(long long value) {
    return static_cast<int>(static_cast<uint32_t>(value));
}

long long wrap64(unsigned long long value) {
    return static_cast<long long>(value);
}

bool both_const(Value* inst) {
    for (Value* op : inst->ops) {
        if (op->kind != ValueKind::CONST) {
            return false;
        }
    }
    return !inst->ops.empty();
}

/* 把一条纯指令的所有常量操作数算成结果. 除零与 INT_MIN / -1 保留原指令. */
bool eval_const(Value* inst, long long& out) {
    Opcode op = inst->op;
    if (inst->type == IRType::I1) {
        long long a = inst->ops[0]->const_val;
        long long b = inst->ops[1]->const_val;
        bool result = false;
        switch (inst->pred) {
            case ICmpPred::EQ: result = (a == b); break;
            case ICmpPred::NE: result = (a != b); break;
            case ICmpPred::SLT: result = (a < b); break;
            case ICmpPred::SGT: result = (a > b); break;
            case ICmpPred::SLE: result = (a <= b); break;
            case ICmpPred::SGE: result = (a >= b); break;
        }
        out = result ? 1 : 0;
        return true;
    }

    if (inst->op == Opcode::ZEXT && inst->ops.size() == 1) {
        out = inst->ops[0]->const_val != 0 ? 1 : 0;
        return true;
    }
    if (inst->op == Opcode::SEXT && inst->ops.size() == 1) {
        out = static_cast<int>(inst->ops[0]->const_val);
        return true;
    }
    if (inst->op == Opcode::TRUNC && inst->ops.size() == 1) {
        out = fold_i32(inst->ops[0]->const_val);
        return true;
    }

    if (inst->ops.size() != 2) {
        return false;
    }
    long long a = inst->ops[0]->const_val;
    long long b = inst->ops[1]->const_val;

    if (inst->type == IRType::I64) {
        unsigned long long ua = static_cast<unsigned long long>(a);
        unsigned long long ub = static_cast<unsigned long long>(b);
        switch (op) {
            case Opcode::ADD: out = wrap64(ua + ub); return true;
            case Opcode::SUB: out = wrap64(ua - ub); return true;
            case Opcode::MUL: out = wrap64(ua * ub); return true;
            case Opcode::AND: out = wrap64(ua & ub); return true;
            case Opcode::OR: out = wrap64(ua | ub); return true;
            case Opcode::XOR: out = wrap64(ua ^ ub); return true;
            case Opcode::SHL: out = wrap64(ua << (ub & 63)); return true;
            case Opcode::LSHR: out = wrap64(ua >> (ub & 63)); return true;
            case Opcode::ASHR: out = static_cast<long long>(a) >> (ub & 63); return true;
            case Opcode::SDIV:
                if (b == 0 || (a == LLONG_MIN && b == -1)) {
                    return false;
                }
                out = a / b;
                return true;
            case Opcode::SREM:
                if (b == 0 || (a == LLONG_MIN && b == -1)) {
                    return false;
                }
                out = a % b;
                return true;
            default: return false;
        }
    }

    int ia = static_cast<int>(a);
    int ib = static_cast<int>(b);
    uint32_t ua = static_cast<uint32_t>(ia);
    uint32_t ub = static_cast<uint32_t>(ib);
    switch (op) {
        case Opcode::ADD: out = fold_i32(static_cast<long long>(ia) + ib); return true;
        case Opcode::SUB: out = fold_i32(static_cast<long long>(ia) - ib); return true;
        case Opcode::MUL: out = fold_i32(static_cast<long long>(ia) * ib); return true;
        case Opcode::AND: out = static_cast<int>(ua & ub); return true;
        case Opcode::OR: out = static_cast<int>(ua | ub); return true;
        case Opcode::XOR: out = static_cast<int>(ua ^ ub); return true;
        case Opcode::SHL: out = static_cast<int>(ua << (ub & 31)); return true;
        case Opcode::LSHR: out = static_cast<int>(ua >> (ub & 31)); return true;
        case Opcode::ASHR: out = ia >> (ib & 31); return true;
        case Opcode::SDIV:
            if (ib == 0 || (ia == INT_MIN && ib == -1)) {
                return false;
            }
            out = ia / ib;
            return true;
        case Opcode::SREM:
            if (ib == 0 || (ia == INT_MIN && ib == -1)) {
                return false;
            }
            out = ia % ib;
            return true;
        default: return false;
    }
}

bool same_value(Value* a, Value* b) {
    if (a == b) {
        return true;
    }
    if (a->kind == ValueKind::CONST && b->kind == ValueKind::CONST) {
        return a->const_val == b->const_val;
    }
    return false;
}

/* 代数恒等式: 能换成就返回 true, 并把替换值写到 replacement. */
bool simplify_algebra(Value* inst, Value*& replacement) {
    Opcode op = inst->op;
    vector<Value*>& ops = inst->ops;

    auto is_const = [](Value* v, long long value) {
        return v->kind == ValueKind::CONST && v->const_val == value;
    };
    auto zero = [&]() { return make_const(inst->type, 0); };
    auto minus_one = [&]() { return make_const(inst->type, -1); };

    switch (op) {
        case Opcode::ADD:
            if (ops.size() == 2 && is_const(ops[0], 0)) {
                replacement = ops[1];
                return true;
            }
            if (ops.size() == 2 && is_const(ops[1], 0)) {
                replacement = ops[0];
                return true;
            }
            return false;
        case Opcode::SUB:
            if (ops.size() == 2 && is_const(ops[1], 0)) {
                replacement = ops[0];
                return true;
            }
            if (ops.size() == 2 && same_value(ops[0], ops[1])) {
                replacement = zero();
                return true;
            }
            return false;
        case Opcode::MUL:
            if (ops.size() == 2 && (is_const(ops[0], 0) || is_const(ops[1], 0))) {
                replacement = zero();
                return true;
            }
            if (ops.size() == 2 && is_const(ops[0], 1)) {
                replacement = ops[1];
                return true;
            }
            if (ops.size() == 2 && is_const(ops[1], 1)) {
                replacement = ops[0];
                return true;
            }
            return false;
        case Opcode::SDIV:
            if (ops.size() == 2 && is_const(ops[1], 1)) {
                replacement = ops[0];
                return true;
            }
            return false;
        case Opcode::SREM:
            if (ops.size() == 2 && (is_const(ops[1], 1) || is_const(ops[1], -1))) {
                replacement = zero();
                return true;
            }
            return false;
        case Opcode::SHL:
        case Opcode::LSHR:
        case Opcode::ASHR:
            if (ops.size() == 2 && is_const(ops[1], 0)) {
                replacement = ops[0];
                return true;
            }
            return false;
        case Opcode::AND:
            if (ops.size() == 2 && same_value(ops[0], ops[1])) {
                replacement = ops[0];
                return true;
            }
            if (ops.size() == 2 && is_const(ops[0], -1)) {
                replacement = ops[1];
                return true;
            }
            if (ops.size() == 2 && is_const(ops[1], -1)) {
                replacement = ops[0];
                return true;
            }
            if (ops.size() == 2 && (is_const(ops[0], 0) || is_const(ops[1], 0))) {
                replacement = zero();
                return true;
            }
            return false;
        case Opcode::OR:
            if (ops.size() == 2 && same_value(ops[0], ops[1])) {
                replacement = ops[0];
                return true;
            }
            if (ops.size() == 2 && is_const(ops[0], 0)) {
                replacement = ops[1];
                return true;
            }
            if (ops.size() == 2 && is_const(ops[1], 0)) {
                replacement = ops[0];
                return true;
            }
            if (ops.size() == 2 && (is_const(ops[0], -1) || is_const(ops[1], -1))) {
                replacement = minus_one();
                return true;
            }
            return false;
        case Opcode::XOR:
            if (ops.size() == 2 && same_value(ops[0], ops[1])) {
                replacement = zero();
                return true;
            }
            if (ops.size() == 2 && is_const(ops[0], 0)) {
                replacement = ops[1];
                return true;
            }
            if (ops.size() == 2 && is_const(ops[1], 0)) {
                replacement = ops[0];
                return true;
            }
            return false;
        case Opcode::ICMP:
            if (ops.size() != 2) {
                return false;
            }
            if (same_value(ops[0], ops[1])) {
                switch (inst->pred) {
                    case ICmpPred::EQ:
                    case ICmpPred::SLE:
                    case ICmpPred::SGE: replacement = make_const(IRType::I1, 1); return true;
                    case ICmpPred::NE:
                    case ICmpPred::SLT:
                    case ICmpPred::SGT: replacement = make_const(IRType::I1, 0); return true;
                }
            }
            return false;
        case Opcode::TRUNC:
            if (ops.size() == 1 && ops[0]->kind == ValueKind::INST &&
                ops[0]->op == Opcode::SEXT) {
                replacement = ops[0]->ops[0];
                return true;
            }
            return false;
        default:
            return false;
    }
}

bool fold_constants(Function* f) {
    bool changed = false;
    for (int round = 0; round < 16; ++round) {
        bool local = false;

        vector<BasicBlock*> blocks = f->blocks;
        for (BasicBlock* bb : blocks) {
            simplify_phis(bb);
        }

        for (BasicBlock* bb : blocks) {
            for (int i = 0; i < static_cast<int>(bb->insts.size());) {
                Value* inst = bb->insts[i];

                if (inst->op == Opcode::PHI || !has_result(inst) || !is_pure(inst)) {
                    i += 1;
                    continue;
                }

                Value* replacement = nullptr;
                bool can_fold = false;

                if (inst->op != Opcode::CALL && inst->op != Opcode::LOAD && both_const(inst)) {
                    long long value = 0;
                    if (eval_const(inst, value)) {
                        replacement = make_const(inst->type, value);
                        can_fold = true;
                    }
                }

                if (!can_fold && simplify_algebra(inst, replacement)) {
                    can_fold = true;
                }

                if (!can_fold) {
                    i += 1;
                    continue;
                }

                replace_uses(inst, replacement);
                erase_inst(inst);
                local = true;
            }
        }

        changed = changed || local;
        if (!local) {
            break;
        }
    }
    return changed;
}

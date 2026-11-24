#include "headers/cse.h"

#include <functional>
#include <map>
#include <vector>

#include "headers/ir_util.h"
using namespace std;

/* 表达式键: 操作码 + 谓词 + 类型 + 两个操作数的 "常量值/SSA 值". */
struct ExprKey {
    Opcode op = Opcode::ADD;
    ICmpPred pred = ICmpPred::EQ;
    IRType type = IRType::I32;
    bool const0 = false;
    bool const1 = false;
    long long val0 = 0;
    long long val1 = 0;
    Value* ptr0 = nullptr;
    Value* ptr1 = nullptr;

    bool operator<(const ExprKey& other) const {
        if (op != other.op) {
            return op < other.op;
        }
        if (pred != other.pred) {
            return pred < other.pred;
        }
        if (type != other.type) {
            return type < other.type;
        }
        if (const0 != other.const0) {
            return const0 < other.const0;
        }
        if (val0 != other.val0) {
            return val0 < other.val0;
        }
        if (ptr0 != other.ptr0) {
            return less<Value*>()(ptr0, other.ptr0);
        }
        if (const1 != other.const1) {
            return const1 < other.const1;
        }
        if (val1 != other.val1) {
            return val1 < other.val1;
        }
        return less<Value*>()(ptr1, other.ptr1);
    }
};

bool cse_op(Opcode op) {
    switch (op) {
        case Opcode::ADD:
        case Opcode::SUB:
        case Opcode::MUL:
        case Opcode::SDIV:
        case Opcode::SREM:
        case Opcode::AND:
        case Opcode::OR:
        case Opcode::XOR:
        case Opcode::SHL:
        case Opcode::LSHR:
        case Opcode::ASHR:
        case Opcode::ICMP:
        case Opcode::ZEXT:
        case Opcode::SEXT:
        case Opcode::TRUNC: return true;
        default: return false;
    }
}

bool commutative(Opcode op, ICmpPred pred) {
    switch (op) {
        case Opcode::ADD:
        case Opcode::MUL:
        case Opcode::AND:
        case Opcode::OR:
        case Opcode::XOR: return true;
        case Opcode::ICMP: return pred == ICmpPred::EQ || pred == ICmpPred::NE;
        default: return false;
    }
}

/* 给操作数一个稳定的先后顺序: 常量按值排, 普通值按地址排. */
bool value_less(Value* a, Value* b) {
    if (a == b) {
        return false;
    }
    bool ca = (a->kind == ValueKind::CONST);
    bool cb = (b->kind == ValueKind::CONST);
    if (ca != cb) {
        return ca;
    }
    if (ca) {
        return a->const_val < b->const_val;
    }
    return less<Value*>()(a, b);
}

void fill_operand(ExprKey& key, Value* v, bool second) {
    bool is_const = (v->kind == ValueKind::CONST);
    long long value = is_const ? v->const_val : 0;
    Value* ptr = is_const ? nullptr : v;
    if (second) {
        key.const1 = is_const;
        key.val1 = value;
        key.ptr1 = ptr;
    } else {
        key.const0 = is_const;
        key.val0 = value;
        key.ptr0 = ptr;
    }
}

struct CseState {
    map<ExprKey, Value*> table;
    map<BasicBlock*, vector<ExprKey>> inserted;
    bool changed = false;
};

void cse_block(BasicBlock* bb, const DomTree& dt, CseState& state) {
    vector<ExprKey>& local = state.inserted[bb];
    local.clear();

    for (int i = 0; i < static_cast<int>(bb->insts.size());) {
        Value* inst = bb->insts[i];
        if (!has_result(inst) || !cse_op(inst->op) || inst->ops.empty()) {
            i += 1;
            continue;
        }

        Value* a = inst->ops[0];
        Value* b = inst->ops.size() > 1 ? inst->ops[1] : nullptr;
        if (b != nullptr && commutative(inst->op, inst->pred) && value_less(b, a)) {
            swap(a, b);
        }

        ExprKey key;
        key.op = inst->op;
        key.pred = inst->pred;
        key.type = inst->type;
        fill_operand(key, a, false);
        if (b != nullptr) {
            fill_operand(key, b, true);
        }

        auto found = state.table.find(key);
        if (found != state.table.end()) {
            replace_uses(inst, found->second);
            erase_inst(inst);
            state.changed = true;
            continue;
        }

        state.table[key] = inst;
        local.push_back(key);
        i += 1;
    }

    auto kids = dt.children.find(bb);
    if (kids != dt.children.end()) {
        for (BasicBlock* child : kids->second) {
            cse_block(child, dt, state);
        }
    }

    for (ExprKey& key : local) {
        state.table.erase(key);
    }
    local.clear();
}

bool run_cse(Function* f) {
    if (f->blocks.empty()) {
        return false;
    }
    DomTree dt = build_dominators(f);
    CseState state;
    cse_block(f->blocks[0], dt, state);
    return state.changed;
}

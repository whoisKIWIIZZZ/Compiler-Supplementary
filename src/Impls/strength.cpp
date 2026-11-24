#include "headers/strength.h"

#include <cstdint>
#include <vector>

#include "headers/ir_util.h"
using namespace std;

int wrap_i32(long long value) {
    return static_cast<int>(static_cast<uint32_t>(value));
}

bool is_pow2(unsigned long long value) {
    return value != 0 && (value & (value - 1)) == 0;
}

int log2_exact(unsigned long long value) {
    int shift = 0;
    while ((1ULL << shift) < value) {
        shift += 1;
    }
    return shift;
}

int ceil_log2(unsigned long long value) {
    if (value <= 1) {
        return 0;
    }
    int shift = 0;
    unsigned long long power = 1;
    while (power < value) {
        power <<= 1;
        shift += 1;
    }
    return shift;
}

Value* emit_binary(Function* f, BasicBlock* bb, Value* pos, Opcode op, IRType type, Value* a,
                   Value* b, const string& hint) {
    Value* inst = make_inst(op, type, f, hint);
    add_operand(inst, a);
    add_operand(inst, b);
    insert_before(bb, pos, inst);
    return inst;
}

/* 乘常数: 2 的幂换移位, 2^k±1 换成一次移位加一次加减. */
bool rewrite_mul(Function* f, Value* inst) {
    if (inst->type != IRType::I32 || inst->ops.size() != 2) {
        return false;
    }
    Value* x = inst->ops[0];
    Value* c = inst->ops[1];
    if (c->kind != ValueKind::CONST) {
        x = inst->ops[1];
        c = inst->ops[0];
    }
    if (c->kind != ValueKind::CONST) {
        return false;
    }

    long long k = c->const_val;
    if (k <= 1) {
        return false;
    }

    Value* result = nullptr;
    if (is_pow2(static_cast<unsigned long long>(k))) {
        int shift = log2_exact(static_cast<unsigned long long>(k));
        result = emit_binary(f, inst->parent, inst, Opcode::SHL, IRType::I32, x,
                             make_const(IRType::I32, shift), "mul.shift");
    } else {
        long long up = k - 1;
        long long down = k + 1;
        if (is_pow2(static_cast<unsigned long long>(up))) {
            int shift = log2_exact(static_cast<unsigned long long>(up));
            Value* shifted = emit_binary(f, inst->parent, inst, Opcode::SHL, IRType::I32, x,
                                         make_const(IRType::I32, shift), "mul.shift");
            result = emit_binary(f, inst->parent, inst, Opcode::ADD, IRType::I32, shifted, x,
                                 "mul.add");
        } else if (is_pow2(static_cast<unsigned long long>(down))) {
            int shift = log2_exact(static_cast<unsigned long long>(down));
            Value* shifted = emit_binary(f, inst->parent, inst, Opcode::SHL, IRType::I32, x,
                                         make_const(IRType::I32, shift), "mul.shift");
            result = emit_binary(f, inst->parent, inst, Opcode::SUB, IRType::I32, shifted, x,
                                 "mul.sub");
        }
    }

    if (result == nullptr) {
        return false;
    }
    replace_uses(inst, result);
    erase_inst(inst);
    return true;
}

/* 有符号常量除法: 先求 |x| / |d|, 再按被除数与除数的符号修正; 取余用 q 反算. */
bool rewrite_div(Function* f, Value* inst) {
    if (inst->type != IRType::I32 || inst->ops.size() != 2) {
        return false;
    }
    Value* x = inst->ops[0];
    Value* c = inst->ops[1];
    if (c->kind != ValueKind::CONST) {
        return false;
    }

    int d = static_cast<int>(c->const_val);
    if (d == 0) {
        return false;
    }

    bool is_rem = (inst->op == Opcode::SREM);
    Value* q = nullptr;

    if (d == 1) {
        q = x;
    } else if (d == -1) {
        q = emit_binary(f, inst->parent, inst, Opcode::SUB, IRType::I32,
                        make_const(IRType::I32, 0), x, "div.neg");
    } else {
        long long dabs = (d < 0) ? -static_cast<long long>(d) : d;
        unsigned long long mag = static_cast<unsigned long long>(dabs);

        if (is_pow2(mag)) {
            int shift = log2_exact(mag);
            Value* sign = emit_binary(f, inst->parent, inst, Opcode::ASHR, IRType::I32, x,
                                      make_const(IRType::I32, 31), "div.sign");
            Value* bias = emit_binary(f, inst->parent, inst, Opcode::AND, IRType::I32, sign,
                                      make_const(IRType::I32, wrap_i32(dabs - 1)), "div.bias");
            Value* sum = emit_binary(f, inst->parent, inst, Opcode::ADD, IRType::I32, x, bias,
                                     "div.sum");
            Value* positive = emit_binary(f, inst->parent, inst, Opcode::ASHR, IRType::I32, sum,
                                          make_const(IRType::I32, shift), "div.shift");
            q = positive;
            if (d < 0) {
                q = emit_binary(f, inst->parent, inst, Opcode::SUB, IRType::I32,
                                make_const(IRType::I32, 0), positive, "div.neg");
            }
        } else {
            int shift = ceil_log2(mag);
            unsigned long long magic = ((1ULL << (32 + shift)) / mag) + 1;
            long long magic_low = static_cast<long long>(magic - (1ULL << 32));

            Value* x64 = make_inst(Opcode::SEXT, IRType::I64, f, "div.wide");
            add_operand(x64, x);
            insert_before(inst->parent, inst, x64);

            Value* sign64 = emit_binary(f, inst->parent, inst, Opcode::ASHR, IRType::I64, x64,
                                        make_const(IRType::I64, 63), "div.sign");
            Value* abs64 = emit_binary(f, inst->parent, inst, Opcode::XOR, IRType::I64, x64,
                                       sign64, "div.abs");
            abs64 = emit_binary(f, inst->parent, inst, Opcode::SUB, IRType::I64, abs64, sign64,
                                "div.abs");
            Value* product = emit_binary(f, inst->parent, inst, Opcode::MUL, IRType::I64, abs64,
                                         make_const(IRType::I64, magic_low), "div.magic");
            Value* high = emit_binary(f, inst->parent, inst, Opcode::LSHR, IRType::I64, product,
                                      make_const(IRType::I64, 32), "div.high");
            Value* total = emit_binary(f, inst->parent, inst, Opcode::ADD, IRType::I64, high,
                                       abs64, "div.total");
            Value* quotient = emit_binary(f, inst->parent, inst, Opcode::LSHR, IRType::I64, total,
                                          make_const(IRType::I64, shift), "div.quot");
            Value* adjust = sign64;
            if (d < 0) {
                adjust = emit_binary(f, inst->parent, inst, Opcode::XOR, IRType::I64, sign64,
                                     make_const(IRType::I64, -1), "div.sign");
            }
            Value* signed_q = emit_binary(f, inst->parent, inst, Opcode::XOR, IRType::I64,
                                          quotient, adjust, "div.fix");
            signed_q = emit_binary(f, inst->parent, inst, Opcode::SUB, IRType::I64, signed_q,
                                   adjust, "div.fix");
            q = make_inst(Opcode::TRUNC, IRType::I32, f, "div.result");
            add_operand(q, signed_q);
            insert_before(inst->parent, inst, q);
        }
    }

    Value* result = q;
    if (is_rem) {
        Value* product = emit_binary(f, inst->parent, inst, Opcode::MUL, IRType::I32, q,
                                     make_const(IRType::I32, d), "rem.product");
        result = emit_binary(f, inst->parent, inst, Opcode::SUB, IRType::I32, x, product,
                             "rem.result");
    }

    replace_uses(inst, result);
    erase_inst(inst);
    return true;
}

// ---------------------------------------------------------------- 派生归纳变量

struct BaseIv {
    Value* phi = nullptr;
    Value* init = nullptr;
    BasicBlock* init_block = nullptr;
    Value* next = nullptr;
    BasicBlock* back_block = nullptr;
    long long step = 0;
};

/* 循环头里形如 phi [init, 外面], [phi + step, 回边] 的 BasicInductionVariable. */
bool collect_bases(const Loop& loop, vector<BaseIv>& bases) {
    for (Value* inst : loop.header->insts) {
        if (inst->op != Opcode::PHI) {
            break;
        }
        if (inst->ops.size() != 2) {
            continue;
        }

        int outside = -1;
        int inside = -1;
        for (int i = 0; i < 2; ++i) {
            if (loop.block_set.count(inst->blocks[i]) != 0) {
                inside = i;
            } else {
                outside = i;
            }
        }
        if (outside < 0 || inside < 0) {
            continue;
        }

        Value* next = inst->ops[inside];
        if (next->kind != ValueKind::INST || next->parent == nullptr ||
            loop.block_set.count(next->parent) == 0) {
            continue;
        }
        if (next->op != Opcode::ADD && next->op != Opcode::SUB) {
            continue;
        }
        if (next->ops.size() != 2 || next->ops[0] != inst) {
            continue;
        }
        if (next->ops[1]->kind != ValueKind::CONST) {
            continue;
        }

        long long step = next->ops[1]->const_val;
        if (next->op == Opcode::SUB) {
            step = -step;
        }
        if (step == 0) {
            continue;
        }

        BaseIv base;
        base.phi = inst;
        base.init = inst->ops[outside];
        base.init_block = inst->blocks[outside];
        base.next = next;
        base.back_block = inst->blocks[inside];
        base.step = step;
        bases.push_back(base);
    }
    return !bases.empty();
}

bool induce_loop(Function* f, Loop& loop) {
    BasicBlock* pre = loop_preheader(loop);
    if (pre == nullptr || terminator(pre) == nullptr) {
        return false;
    }

    vector<BaseIv> bases;
    collect_bases(loop, bases);
    if (bases.empty()) {
        return false;
    }

    struct Candidate {
        Value* mul = nullptr;
        BaseIv base;
        int k = 0;
    };
    vector<Candidate> candidates;

    for (BasicBlock* bb : loop.blocks) {
        for (Value* inst : bb->insts) {
            if (inst->op != Opcode::MUL || inst->type != IRType::I32 || inst->ops.size() != 2) {
                continue;
            }
            if (inst->users.empty()) {
                continue;
            }
            for (BaseIv& base : bases) {
                Value* x = inst->ops[0];
                Value* c = inst->ops[1];
                if (c->kind != ValueKind::CONST) {
                    x = inst->ops[1];
                    c = inst->ops[0];
                }
                if (c->kind != ValueKind::CONST || x != base.phi) {
                    continue;
                }
                if (inst == base.next) {
                    continue;
                }
                Candidate cand;
                cand.mul = inst;
                cand.base = base;
                cand.k = static_cast<int>(c->const_val);
                candidates.push_back(cand);
                break;
            }
        }
    }

    bool changed = false;
    for (Candidate& cand : candidates) {
        BaseIv& base = cand.base;
        if (cand.mul->parent == nullptr) {
            continue;
        }

        Value* phi = make_inst(Opcode::PHI, IRType::I32, f, base.phi->name + ".derived");
        insert_phi(loop.header, phi);

        // 循环外的初值: init * k, 常量直接算.
        Value* init_value = nullptr;
        if (base.init->kind == ValueKind::CONST) {
            init_value = make_const(IRType::I32, wrap_i32(base.init->const_val * cand.k));
        } else {
            init_value = emit_binary(f, pre, terminator(pre), Opcode::MUL, IRType::I32, base.init,
                                     make_const(IRType::I32, cand.k), "iv.init");
        }
        add_incoming(phi, init_value, base.init_block);

        // 回边: 上一次的派生值加上 step * k.
        long long delta = base.step * cand.k;
        Value* next_value = phi;
        if (delta != 0) {
            BasicBlock* back = base.back_block;
            next_value = emit_binary(f, back, terminator(back), Opcode::ADD, IRType::I32, phi,
                                     make_const(IRType::I32, wrap_i32(delta)), "iv.step");
        }
        add_incoming(phi, next_value, base.back_block);

        replace_uses(cand.mul, phi);
        erase_inst(cand.mul);
        changed = true;
    }
    return changed;
}

bool run_ivsr(Function* f) {
    if (f->blocks.empty()) {
        return false;
    }
    ensure_preheaders(f);
    DomTree dt = build_dominators(f);
    vector<Loop> loops = find_loops(f, dt);

    bool changed = false;
    for (Loop& loop : loops) {
        changed = induce_loop(f, loop) || changed;
    }
    return changed;
}

bool strength_reduce(Function* f) {
    bool changed = false;
    changed = run_ivsr(f) || changed;

    vector<Value*> candidates;
    for (BasicBlock* bb : f->blocks) {
        for (Value* inst : bb->insts) {
            if (inst->op == Opcode::MUL) {
                candidates.push_back(inst);
            } else if (inst->op == Opcode::SDIV || inst->op == Opcode::SREM) {
                candidates.push_back(inst);
            }
        }
    }

    for (Value* inst : candidates) {
        if (inst->parent == nullptr) {
            continue;
        }
        if (inst->op == Opcode::MUL) {
            changed = rewrite_mul(f, inst) || changed;
        } else {
            changed = rewrite_div(f, inst) || changed;
        }
    }
    return changed;
}

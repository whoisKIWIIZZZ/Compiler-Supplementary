#include "headers/codegen.h"

#include <iterator>
#include <map>
#include <string>
#include <vector>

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

// ---------------------------------------------------------------- 小工具

/* 能否直接放进 I 型指令的 12 位有符号立即数. */
bool fits_imm12(int64_t v) {
    return v >= -2048 && v <= 2047;
}

/* 拼一条指令. */
Instr make_instr(MirOpcode op, vector<Operand> ops) {
    Instr in;
    in.op = op;
    in.ops = std::move(ops);
    return in;
}

/* 往块 b 末尾追加一条指令. */
void emit(Block* b, MirOpcode op, vector<Operand> ops) {
    b->instrs.push_back(make_instr(op, std::move(ops)));
}

Operand reg_op(Reg r) {
    return Operand::make_reg(r);
}

Operand phys_op(unsigned int id) {
    return Operand::make_reg(Reg{id});
}

// ---------------------------------------------------------------- 第四部分 · 指令选择

/* 一个函数做指令选择时的状态. */
struct IselContext {
    const Function* func = nullptr;
    MirFunction* mf = nullptr;
    map<const Value*, Reg> vregs;            // 有结果的 IR 值 (含形参) -> 虚拟寄存器
    map<const Value*, int> slots;            // alloca -> 栈槽
    map<const BasicBlock*, Block*> blocks;   // IR 块 -> MIR 块
    int split_count = 0;                     // 拆关键边时新建块的编号
};

/* IR 块的汇编标号. 入口块就是函数名, 其余是 .L函数名.块名; 函数名里没有点,
   所以第一个点之后的部分不会和别的函数撞名. */
string block_label(const Function* f, const BasicBlock* bb, bool is_entry) {
    if (is_entry) {
        return f->name;
    }
    return ".L" + f->name + "." + bb->name;
}

/* IR 值对应的虚拟寄存器, 第一次见到时分配. phi 的来源可能排在定义之前, 所以按需分配. */
Reg vreg_of(IselContext& ctx, const Value* v) {
    auto it = ctx.vregs.find(v);
    if (it != ctx.vregs.end()) {
        return it->second;
    }

    Reg r = ctx.mf->new_vreg();
    if (v->type == IRType::I64) {
        ctx.mf->wide_regs.insert(r.id);
    }
    ctx.vregs[v] = r;
    return r;
}

/* 把操作数放进寄存器: 常量 0 用 zero, 其余常量 li 到一个新虚拟寄存器. */
Reg value_reg(IselContext& ctx, Block* b, const Value* v) {
    if (v->kind != ValueKind::CONST) {
        return vreg_of(ctx, v);
    }

    if (v->const_val == 0) {
        return Reg{ZERO};
    }
    Reg r = ctx.mf->new_vreg();
    if (v->type == IRType::I64) {
        ctx.mf->wide_regs.insert(r.id);
    }
    emit(b, MirOpcode::LI, {reg_op(r), Operand::make_imm(v->const_val)});
    return r;
}

/* 块开头是不是有 phi. */
bool has_phi(const BasicBlock* bb) {
    if (bb->insts.empty()) {
        return false;
    }
    return bb->insts[0]->op == Opcode::PHI;
}

/*  phi 消除: 在从 from 走到 to 的边上, 把 to 的每个 phi 设成来自 from 的值.

    输入: b 为承载这些拷贝的 MIR 块 (from 自己, 或拆关键边得到的新块).
    过程: 同一个块的 phi 语义上是同时赋值的 (并行拷贝), 直接逐个 mv 可能先覆盖了
        后面还要读的 phi. 所以分两轮: 先把所有来源拷到新的临时寄存器, 再拷给各 phi.
    输出: 拷贝指令追加到 b 末尾. */
void emit_phicopies(IselContext& ctx, Block* b, const BasicBlock* from, const BasicBlock* to) {
    vector<Reg> phi_regs;
    vector<Reg> temps;

    for (const Value* x : to->insts) {
        if (x->op != Opcode::PHI) {
            break;
        }

        // 找到来自 from 的那一项.
        const Value* incoming = nullptr;
        for (size_t i = 0; i < x->blocks.size(); ++i) {
            if (x->blocks[i] == from) {
                incoming = x->ops[i];
                break;
            }
        }
        if (incoming == nullptr) {
            continue;
        }

        Reg src = value_reg(ctx, b, incoming);
        Reg tmp = ctx.mf->new_vreg();
        emit(b, MirOpcode::MV, {reg_op(tmp), reg_op(src)});
        phi_regs.push_back(vreg_of(ctx, x));
        temps.push_back(tmp);
    }

    for (size_t i = 0; i < phi_regs.size(); ++i) {
        emit(b, MirOpcode::MV, {reg_op(phi_regs[i]), reg_op(temps[i])});
    }
}

/* 条件跳转的一个目标. 目标有 phi 时这条边是关键边 (from 有两个后继),
   要新建一个块放 phi 拷贝再跳过去, 返回新块的标号; 否则直接返回目标的标号. */
string branch_target(IselContext& ctx, const BasicBlock* from, const BasicBlock* to) {
    Block* target = ctx.blocks[to];
    if (!has_phi(to)) {
        return target->label;
    }

    ctx.mf->blocks.push_back(Block{});
    Block* split = &ctx.mf->blocks.back();
    split->label = ".L" + ctx.func->name + ".split" + to_string(ctx.split_count);
    ctx.split_count += 1;

    emit_phicopies(ctx, split, from, to);
    emit(split, MirOpcode::J, {Operand::make_label(target->label)});
    return split->label;
}

/* icmp 的结果 (0 或 1) 算进 rd. 只用 slt / seqz / snez / xori 这几条. */
void select_icmp(IselContext& ctx, Block* b, ICmpPred pred, Reg rd, Reg lhs, Reg rhs) {
    switch (pred) {
        case ICmpPred::EQ:
        case ICmpPred::NE: {
            // 相等等价于差为 0. 两边都是符号扩展的 32 位数, 64 位相减不会误判.
            Reg diff = ctx.mf->new_vreg();
            emit(b, MirOpcode::SUB, {reg_op(diff), reg_op(lhs), reg_op(rhs)});
            MirOpcode op = (pred == ICmpPred::EQ) ? MirOpcode::SEQZ : MirOpcode::SNEZ;
            emit(b, op, {reg_op(rd), reg_op(diff)});
            break;
        }
        case ICmpPred::SLT: {
            emit(b, MirOpcode::SLT, {reg_op(rd), reg_op(lhs), reg_op(rhs)});
            break;
        }
        case ICmpPred::SGT: {
            emit(b, MirOpcode::SLT, {reg_op(rd), reg_op(rhs), reg_op(lhs)});
            break;
        }
        case ICmpPred::SLE: {
            // a <= b 等价于 !(b < a).
            Reg lt = ctx.mf->new_vreg();
            emit(b, MirOpcode::SLT, {reg_op(lt), reg_op(rhs), reg_op(lhs)});
            emit(b, MirOpcode::XORI, {reg_op(rd), reg_op(lt), Operand::make_imm(1)});
            break;
        }
        case ICmpPred::SGE: {
            // a >= b 等价于 !(a < b).
            Reg lt = ctx.mf->new_vreg();
            emit(b, MirOpcode::SLT, {reg_op(lt), reg_op(lhs), reg_op(rhs)});
            emit(b, MirOpcode::XORI, {reg_op(rd), reg_op(lt), Operand::make_imm(1)});
            break;
        }
    }
}

/* 算术 Opcode -> RISC-V 指令. i32 用 W 形式, 强度削减产生的 i64 中间值用 64 位形式. */
MirOpcode arith_mir(Opcode op, IRType type) {
    bool wide = (type == IRType::I64);
    switch (op) {
        case Opcode::ADD: return wide ? MirOpcode::ADD : MirOpcode::ADDW;
        case Opcode::SUB: return wide ? MirOpcode::SUB : MirOpcode::SUBW;
        case Opcode::MUL: return wide ? MirOpcode::MUL : MirOpcode::MULW;
        case Opcode::SDIV: return wide ? MirOpcode::DIV : MirOpcode::DIVW;
        default: return wide ? MirOpcode::REM : MirOpcode::REMW;
    }
}

/* 移位 Opcode -> RISC-V 指令. 移位量由 IR 常量给出, 这里只处理立即数形式. */
MirOpcode shift_mir(Opcode op, IRType type) {
    bool wide = (type == IRType::I64);
    switch (op) {
        case Opcode::SHL: return wide ? MirOpcode::SLLI : MirOpcode::SLLIW;
        case Opcode::LSHR: return wide ? MirOpcode::SRLI : MirOpcode::SRLIW;
        default: return wide ? MirOpcode::SRAI : MirOpcode::SRAIW;
    }
}

/*  一次调用

    输入: x 为 CALL 指令, b 为当前 MIR 块.
    过程:
      · 第 9 个及以后的实参写到 sp 起的栈参数区, 每个占 8 字节, 并更新 max_call_stack_args.
      · 前 8 个实参 mv 到 a0-a7.
      · 发 call, 有返回值时立刻从 a0 mv 到结果的虚拟寄存器.
    输出: 指令追加到 b 末尾. */
void select_call(IselContext& ctx, Block* b, const Value* x) {
    MirFunction* mf = ctx.mf;
    int n = static_cast<int>(x->ops.size());

    // 先写栈上的参数, 再填参数寄存器.
    int stack_args = n > 8 ? n - 8 : 0;
    if (stack_args > mf->max_call_stack_args) {
        mf->max_call_stack_args = stack_args;
    }
    for (int i = 8; i < n; ++i) {
        Reg r = value_reg(ctx, b, x->ops[i]);
        emit(b, MirOpcode::SW, {reg_op(r), Operand::make_mem(Reg{SP}, 8 * (i - 8))});
    }

    for (int i = 0; i < n && i < 8; ++i) {
        Reg r = value_reg(ctx, b, x->ops[i]);
        emit(b, MirOpcode::MV, {phys_op(A0 + i), reg_op(r)});
    }

    Instr call = make_instr(MirOpcode::CALL, {Operand::make_symbol(x->callee->name)});
    call.num_args = n;
    b->instrs.push_back(call);
    mf->has_call = true;

    if (x->type != IRType::VOID) {
        emit(b, MirOpcode::MV, {reg_op(vreg_of(ctx, x)), phys_op(A0)});
    }
}

/* 一条 IR 指令 -> 若干条 MIR 指令. bb 为 x 所在的 IR 块. */
void select_inst(IselContext& ctx, Block* b, const BasicBlock* bb, const Value* x) {
    switch (x->op) {
        case Opcode::ADD:
        case Opcode::SUB:
        case Opcode::MUL:
        case Opcode::SDIV:
        case Opcode::SREM: {
            Reg lhs = value_reg(ctx, b, x->ops[0]);
            Reg rhs = value_reg(ctx, b, x->ops[1]);
            Reg dest = vreg_of(ctx, x);
            emit(b, arith_mir(x->op, x->type), {reg_op(dest), reg_op(lhs), reg_op(rhs)});
            break;
        }
        case Opcode::AND:
        case Opcode::OR:
        case Opcode::XOR: {
            Reg lhs = value_reg(ctx, b, x->ops[0]);
            Reg rhs = value_reg(ctx, b, x->ops[1]);
            MirOpcode op = (x->op == Opcode::AND) ? MirOpcode::AND
                         : (x->op == Opcode::OR) ? MirOpcode::OR : MirOpcode::XOR;
            emit(b, op, {reg_op(vreg_of(ctx, x)), reg_op(lhs), reg_op(rhs)});
            break;
        }
        case Opcode::SHL:
        case Opcode::LSHR:
        case Opcode::ASHR: {
            // 移位量是编译期常量; 强度削减不会生成变量移位.
            if (x->ops[1]->kind != ValueKind::CONST) {
                TODO("variable shift (codegen)");
            }
            Reg src = value_reg(ctx, b, x->ops[0]);
            Operand amount = Operand::make_imm(x->ops[1]->const_val);
            emit(b, shift_mir(x->op, x->type), {reg_op(vreg_of(ctx, x)), reg_op(src), amount});
            break;
        }
        case Opcode::SEXT: {
            // 后端里 i32 值始终按 32 位符号扩展保存在寄存器中, sext 不需要额外指令.
            Reg src = value_reg(ctx, b, x->ops[0]);
            emit(b, MirOpcode::MV, {reg_op(vreg_of(ctx, x)), reg_op(src)});
            break;
        }
        case Opcode::TRUNC: {
            // 截断到低 32 位并重新符号扩展: addiw rd, rs, 0.
            Reg src = value_reg(ctx, b, x->ops[0]);
            emit(b, MirOpcode::ADDIW,
                 {reg_op(vreg_of(ctx, x)), reg_op(src), Operand::make_imm(0)});
            break;
        }
        case Opcode::ICMP: {
            Reg lhs = value_reg(ctx, b, x->ops[0]);
            Reg rhs = value_reg(ctx, b, x->ops[1]);
            select_icmp(ctx, b, x->pred, vreg_of(ctx, x), lhs, rhs);
            break;
        }
        case Opcode::ZEXT: {
            // i1 在寄存器里已经是 0 或 1, 零扩展就是一次拷贝.
            Reg src = value_reg(ctx, b, x->ops[0]);
            emit(b, MirOpcode::MV, {reg_op(vreg_of(ctx, x)), reg_op(src)});
            break;
        }
        case Opcode::ALLOCA: {
            // 栈槽在 select_function 开头已经分好, 这里不生成指令.
            break;
        }
        case Opcode::LOAD: {
            int slot = ctx.slots[x->ops[0]];
            emit(b, MirOpcode::LW, {reg_op(vreg_of(ctx, x)), Operand::make_slot(slot)});
            break;
        }
        case Opcode::STORE: {
            Reg v = value_reg(ctx, b, x->ops[0]);
            int slot = ctx.slots[x->ops[1]];
            emit(b, MirOpcode::SW, {reg_op(v), Operand::make_slot(slot)});
            break;
        }
        case Opcode::BR: {
            const BasicBlock* to = x->blocks[0];
            emit_phicopies(ctx, b, bb, to);
            emit(b, MirOpcode::J, {Operand::make_label(ctx.blocks[to]->label)});
            break;
        }
        case Opcode::CONDBR: {
            Reg cond = value_reg(ctx, b, x->ops[0]);
            const BasicBlock* if_true = x->blocks[0];
            const BasicBlock* if_false = x->blocks[1];

            if (if_true == if_false) {
                // 两个目标相同, 退化成无条件跳转, 不是关键边.
                emit_phicopies(ctx, b, bb, if_true);
                emit(b, MirOpcode::J, {Operand::make_label(ctx.blocks[if_true]->label)});
                break;
            }

            string true_label = branch_target(ctx, bb, if_true);
            string false_label = branch_target(ctx, bb, if_false);
            Operand true_target = Operand::make_label(true_label);
            emit(b, MirOpcode::BNE, {reg_op(cond), phys_op(ZERO), true_target});
            emit(b, MirOpcode::J, {Operand::make_label(false_label)});
            break;
        }
        case Opcode::RET: {
            if (!x->ops.empty()) {
                Reg v = value_reg(ctx, b, x->ops[0]);
                emit(b, MirOpcode::MV, {phys_op(A0), reg_op(v)});
            }
            emit(b, MirOpcode::RET, {});
            break;
        }
        case Opcode::CALL: {
            select_call(ctx, b, x);
            break;
        }
        case Opcode::PHI: {
            // phi 的值由各前驱边上的拷贝写入, 这里不生成指令.
            break;
        }
    }
}

/* 按跳转指令里的标号填每个块的 succs 与 preds, 活跃分析要用. */
void link_blocks(MirFunction& mf) {
    map<string, Block*> by_label;
    for (Block& b : mf.blocks) {
        by_label[b.label] = &b;
    }

    for (Block& b : mf.blocks) {
        for (const Instr& in : b.instrs) {
            for (const Operand& o : in.ops) {
                if (o.kind != Operand::Kind::Label) {
                    continue;
                }
                Block* target = by_label[o.name];
                b.succs.push_back(target);
                target->preds.push_back(&b);
            }
        }
    }
}

/*  一个函数的指令选择

    输入: f 为有函数体的 IR 函数.
    过程:
      · 先给每个 IR 块建好 MIR 块 (标号), 再给每个 alloca 分一个 4 字节栈槽.
      · 入口块开头把形参搬进虚拟寄存器: 前 8 个来自 a0-a7,
        其余来自调用者的栈参数区, 用帧指针 s0 (等于进入函数时的 sp) 定位.
      · 逐块逐条调 select_inst; 拆关键边新建的块追加在函数末尾.
      · 最后连好块之间的前驱后继.
    输出: 新建的 MirFunction, 里面全是虚拟寄存器. */
unique_ptr<MirFunction> select_function(const Function* f) {
    unique_ptr<MirFunction> mf(new MirFunction);
    mf->name = f->name;
    mf->num_params = static_cast<int>(f->args.size());

    IselContext ctx;
    ctx.func = f;
    ctx.mf = mf.get();

    // 先建好所有块, 跳转时才能拿到目标标号.
    for (size_t i = 0; i < f->blocks.size(); ++i) {
        const BasicBlock* bb = f->blocks[i];
        mf->blocks.push_back(Block{});
        Block* b = &mf->blocks.back();
        b->label = block_label(f, bb, i == 0);
        ctx.blocks[bb] = b;
    }

    // 每个 alloca 一个栈槽.
    for (const BasicBlock* bb : f->blocks) {
        for (const Value* x : bb->insts) {
            if (x->op == Opcode::ALLOCA) {
                ctx.slots[x] = mf->new_slot(4, 4);
            }
        }
    }

    // 形参搬进虚拟寄存器.
    Block* entry = ctx.blocks[f->blocks[0]];
    for (size_t i = 0; i < f->args.size(); ++i) {
        Reg r = vreg_of(ctx, f->args[i]);
        if (i < 8) {
            emit(entry, MirOpcode::MV, {reg_op(r), phys_op(A0 + static_cast<unsigned int>(i))});
        } else {
            int64_t offset = 8 * (static_cast<int64_t>(i) - 8);
            emit(entry, MirOpcode::LW, {reg_op(r), Operand::make_mem(Reg{S0}, offset)});
        }
    }

    for (const BasicBlock* bb : f->blocks) {
        Block* b = ctx.blocks[bb];
        for (const Value* x : bb->insts) {
            select_inst(ctx, b, bb, x);
        }
    }

    link_blocks(*mf);
    return mf;
}

unique_ptr<MirModule> select_instructions(const Module& m) {
    unique_ptr<MirModule> mm(new MirModule);
    for (const Function* f : m.funcs) {
        if (f->is_declare) {
            continue;
        }
        mm->functions.push_back(select_function(f));
    }
    return mm;
}

// ---------------------------------------------------------------- 第四部分 · 寄存器分配

/*  SpillAll 基线分配

    输入: f 为指令选择后的函数, 里面可以有任意多个虚拟寄存器.
    过程:
      · i32 虚拟寄存器分 4 字节栈槽, 用 lw / sw 存取; 强度削减产生的 i64 中间值
        分 8 字节栈槽, 用 ld / sd 存取, 高 32 位不会丢.
      · 逐条指令: 用到的虚拟寄存器依次装进 t0、t1 (一条指令最多读两个寄存器),
        在指令前插对应的 load; 定义的虚拟寄存器若同时被读就沿用它的 scratch,
        否则写 t0, 在指令后插对应的 store 写回栈槽.
      · t2 不参与, 留给 lower_frame 处理超出 12 位的偏移.
    输出: 无返回值. f 里不再有虚拟寄存器, 也没有用到 callee-saved 寄存器. */
void spill_all(MirFunction& f) {
    map<unsigned int, int> slot_of;
    auto slot_for = [&](Reg r) {
        auto it = slot_of.find(r.id);
        if (it != slot_of.end()) {
            return it->second;
        }
        bool wide = f.wide_regs.count(r.id) != 0;
        int slot = f.new_slot(wide ? 8 : 4, wide ? 8 : 4);
        slot_of[r.id] = slot;
        return slot;
    };

    const unsigned int scratch_regs[] = {T0, T1};

    for (Block& b : f.blocks) {
        for (auto it = b.instrs.begin(); it != b.instrs.end(); ++it) {
            // 这条指令读到的虚拟寄存器, 去重后依次分给 t0、t1.
            map<unsigned int, Reg> scratch;
            int next = 0;
            for (Reg r : it->uses()) {
                if (!r.is_virtual() || scratch.count(r.id) != 0) {
                    continue;
                }
                Reg t{scratch_regs[next]};
                next += 1;
                scratch[r.id] = t;
                Operand from = Operand::make_slot(slot_for(r));
                MirOpcode load_op = f.wide_regs.count(r.id) != 0 ? MirOpcode::LD : MirOpcode::LW;
                Instr reload = make_instr(load_op, {reg_op(t), from});
                b.instrs.insert(it, reload);
            }

            // 定义的虚拟寄存器: 没被读过时写到 t0, 读写在同一条指令里, 不会互相干扰.
            Reg def{ZERO};
            bool has_def = false;
            for (Reg r : it->defs()) {
                if (!r.is_virtual()) {
                    continue;
                }
                def = r;
                has_def = true;
                if (scratch.count(r.id) == 0) {
                    scratch[r.id] = Reg{T0};
                }
            }

            // 把指令里的虚拟寄存器换成 scratch.
            for (Operand& o : it->ops) {
                bool is_reg = (o.kind == Operand::Kind::Reg || o.kind == Operand::Kind::Mem);
                if (is_reg && o.reg.is_virtual()) {
                    o.reg = scratch[o.reg.id];
                }
            }

            if (has_def) {
                Operand to = Operand::make_slot(slot_for(def));
                MirOpcode store_op =
                    f.wide_regs.count(def.id) != 0 ? MirOpcode::SD : MirOpcode::SW;
                Instr spill = make_instr(store_op, {reg_op(scratch[def.id]), to});
                it = b.instrs.insert(std::next(it), spill);
            }
        }
    }
}

void allocate_registers(MirFunction& f, RegAllocKind kind) {
    if (kind == RegAllocKind::LinearScan) {
        TODO("allocate_registers LinearScan (part 6, codegen/codegen.cpp)");
    }
    spill_all(f);
}

// ---------------------------------------------------------------- 第四部分 · 栈帧

/* 访存指令的偏移超出 12 位时, 先用 t2 算出地址: li t2, off; add t2, base, t2; op reg, 0(t2).
   生成的指令插在 pos 之前, 原指令改成以 t2 为基址. */
void legalize_mem(list<Instr>& instrs, list<Instr>::iterator pos) {
    for (Operand& o : pos->ops) {
        if (o.kind != Operand::Kind::Mem || fits_imm12(o.imm)) {
            continue;
        }
        instrs.insert(pos, make_instr(MirOpcode::LI, {phys_op(T2), Operand::make_imm(o.imm)}));
        instrs.insert(pos, make_instr(MirOpcode::ADD, {phys_op(T2), reg_op(o.reg), phys_op(T2)}));
        o.reg = Reg{T2};
        o.imm = 0;
    }
}

/* rd = rs + imm, imm 超出 12 位时借 t0 中转. 用于调整 sp 与设置帧指针,
   只在序言尾声里用, 那时 t0 没有存活的值. */
void emit_addimm(list<Instr>& out, list<Instr>::iterator pos, unsigned int rd, unsigned int rs,
                 int64_t imm) {
    if (fits_imm12(imm)) {
        Operand v = Operand::make_imm(imm);
        out.insert(pos, make_instr(MirOpcode::ADDI, {phys_op(rd), phys_op(rs), v}));
        return;
    }
    out.insert(pos, make_instr(MirOpcode::LI, {phys_op(T0), Operand::make_imm(imm)}));
    out.insert(pos, make_instr(MirOpcode::ADD, {phys_op(rd), phys_op(rs), phys_op(T0)}));
}

/*  栈帧布局与序言尾声

    输入: f 为寄存器分配后的函数, 只剩物理寄存器与 Slot 操作数.
    过程:
      · 从 sp 往上依次是: 调用参数区 (max_call_stack_args 个 8 字节),
        各栈槽 (按 align 对齐), 保存区 (ra、s0、used_callee_saved, 每个 8 字节);
        总大小向上取整到 16.
      · 要保存的寄存器: 有调用时保存 ra; 形参超过 8 个时要用 s0 当帧指针读栈参数, 保存 s0;
        再加上寄存器分配用到的 callee-saved.
      · 所有 Slot 换成 Mem(sp, 偏移), 再把超出 12 位的偏移经 t2 改写.
      · 入口块开头插序言: 下移 sp, 保存寄存器, 需要时令 s0 = 原 sp.
        每条 ret 前插尾声: 恢复寄存器, 上移 sp.
    输出: 无返回值, f 原地改写. */
void lower_frame(MirFunction& f) {
    // 第一步: 算出每个栈槽的偏移.
    int64_t offset = 8 * static_cast<int64_t>(f.max_call_stack_args);
    for (StackSlot& s : f.stack_slots) {
        int64_t align = s.align;
        offset = (offset + align - 1) / align * align;
        s.offset = offset;
        offset += s.size;
    }

    // 第二步: 决定要保存哪些寄存器, 放在帧顶.
    vector<unsigned int> saved;
    if (f.has_call) {
        saved.push_back(RA);
    }
    bool needs_fp = f.num_params > 8;
    if (needs_fp) {
        saved.push_back(S0);
    }
    for (unsigned int r : f.used_callee_saved) {
        if (r != S0) {
            saved.push_back(r);
        }
    }
    offset = (offset + 7) / 8 * 8;
    offset += 8 * static_cast<int64_t>(saved.size());
    int64_t frame_size = (offset + 15) / 16 * 16;

    // 第三步: Slot 换成 sp 偏移, 并处理大偏移.
    for (Block& b : f.blocks) {
        for (auto it = b.instrs.begin(); it != b.instrs.end(); ++it) {
            for (Operand& o : it->ops) {
                if (o.kind != Operand::Kind::Slot) {
                    continue;
                }
                int64_t slot_offset = f.stack_slots[o.slot].offset + o.imm;
                o = Operand::make_mem(Reg{SP}, slot_offset);
            }
            legalize_mem(b.instrs, it);
        }
    }

    if (frame_size == 0) {
        return;
    }

    // 第四步: 入口块开头插序言.
    list<Instr>& entry = f.blocks.front().instrs;
    auto first = entry.begin();
    emit_addimm(entry, first, SP, SP, -frame_size);
    for (size_t i = 0; i < saved.size(); ++i) {
        int64_t at = frame_size - 8 * static_cast<int64_t>(i + 1);
        Operand mem = Operand::make_mem(Reg{SP}, at);
        auto save = entry.insert(first, make_instr(MirOpcode::SD, {phys_op(saved[i]), mem}));
        legalize_mem(entry, save);
    }
    if (needs_fp) {
        emit_addimm(entry, first, S0, SP, frame_size);
    }

    // 第五步: 每条 ret 前插尾声.
    for (Block& b : f.blocks) {
        for (auto it = b.instrs.begin(); it != b.instrs.end(); ++it) {
            if (it->op != MirOpcode::RET) {
                continue;
            }
            for (size_t i = 0; i < saved.size(); ++i) {
                int64_t at = frame_size - 8 * static_cast<int64_t>(i + 1);
                Operand mem = Operand::make_mem(Reg{SP}, at);
                Instr restore = make_instr(MirOpcode::LD, {phys_op(saved[i]), mem});
                auto load = b.instrs.insert(it, restore);
                legalize_mem(b.instrs, load);
            }
            emit_addimm(b.instrs, it, SP, SP, frame_size);
        }
    }
}

// ---------------------------------------------------------------- 第六部分 · 窥孔

void run_peephole(MirFunction& f, bool before_regalloc) {
    (void)f;
    (void)before_regalloc;
    TODO("run_peephole (part 6, codegen/codegen.cpp)");
}

// ---------------------------------------------------------------- 第四部分 · 汇编输出

/* 指令助记符. SGT 与 NEG 在 print_instr 里单独处理. */
const char* mnemonic(MirOpcode op) {
    switch (op) {
        case MirOpcode::ADD: return "add";
        case MirOpcode::ADDW: return "addw";
        case MirOpcode::SUB: return "sub";
        case MirOpcode::SUBW: return "subw";
        case MirOpcode::MUL: return "mul";
        case MirOpcode::MULW: return "mulw";
        case MirOpcode::DIV: return "div";
        case MirOpcode::DIVW: return "divw";
        case MirOpcode::REM: return "rem";
        case MirOpcode::REMW: return "remw";
        case MirOpcode::AND: return "and";
        case MirOpcode::OR: return "or";
        case MirOpcode::XOR: return "xor";
        case MirOpcode::SLT: return "slt";
        case MirOpcode::SLTU: return "sltu";
        case MirOpcode::SGT: return "sgt";
        case MirOpcode::ADDI: return "addi";
        case MirOpcode::ADDIW: return "addiw";
        case MirOpcode::XORI: return "xori";
        case MirOpcode::ANDI: return "andi";
        case MirOpcode::ORI: return "ori";
        case MirOpcode::SLTI: return "slti";
        case MirOpcode::SLLI: return "slli";
        case MirOpcode::SRLI: return "srli";
        case MirOpcode::SRAI: return "srai";
        case MirOpcode::SLLIW: return "slliw";
        case MirOpcode::SRLIW: return "srliw";
        case MirOpcode::SRAIW: return "sraiw";
        case MirOpcode::LI: return "li";
        case MirOpcode::MV: return "mv";
        case MirOpcode::SEQZ: return "seqz";
        case MirOpcode::SNEZ: return "snez";
        case MirOpcode::NEG: return "negw";
        case MirOpcode::LW: return "lw";
        case MirOpcode::SW: return "sw";
        case MirOpcode::LD: return "ld";
        case MirOpcode::SD: return "sd";
        case MirOpcode::BEQ: return "beq";
        case MirOpcode::BNE: return "bne";
        case MirOpcode::BLT: return "blt";
        case MirOpcode::BGE: return "bge";
        case MirOpcode::BGT: return "bgt";
        case MirOpcode::BLE: return "ble";
        case MirOpcode::J: return "j";
        case MirOpcode::CALL: return "call";
        case MirOpcode::RET: return "ret";
    }
    return "?";
}

/* 一个操作数的汇编写法. */
string operand_text(const Operand& o) {
    switch (o.kind) {
        case Operand::Kind::Reg: return phys_reg_name(o.reg.id);
        case Operand::Kind::Imm: return to_string(o.imm);
        case Operand::Kind::Label: return o.name;
        case Operand::Kind::Symbol: return o.name;
        case Operand::Kind::Mem: return to_string(o.imm) + "(" + phys_reg_name(o.reg.id) + ")";
        case Operand::Kind::Slot: return "<slot" + to_string(o.slot) + ">";
    }
    return "?";
}

/* 打印一条指令, 操作数按 ops 顺序以逗号分隔. */
void print_instr(const Instr& in, ostream& out) {
    out << "    " << mnemonic(in.op);
    for (size_t i = 0; i < in.ops.size(); ++i) {
        out << (i == 0 ? " " : ", ") << operand_text(in.ops[i]);
    }
    if (!in.comment.empty()) {
        out << "  # " << in.comment;
    }
    out << "\n";
}

void print_assembly(const MirModule& m, ostream& out) {
    out << "    .text\n";
    for (const unique_ptr<MirFunction>& f : m.functions) {
        out << "\n    .globl " << f->name << "\n";
        out << "    .type " << f->name << ", @function\n";
        for (const Block& b : f->blocks) {
            out << b.label << ":\n";
            for (const Instr& in : b.instrs) {
                print_instr(in, out);
            }
        }
        out << "    .size " << f->name << ", .-" << f->name << "\n";
    }
}

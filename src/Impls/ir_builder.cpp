#include "headers/ir_builder.h"
using namespace std;

// 新建一条指令 (还没放进任何块)
Value* new_inst(Opcode op,IRType type){
    Value* x = new Value;
    x->kind = ValueKind::INST;
    x->op = op;
    x->type = type;
    return x;
}

// 追加到当前块末尾
Value* append(IRBuilder* b,Value* x){
    x->parent = b->block;
    b->block->insts.push_back(x);
    return x;
}

void IRBuilder::setBlock(BasicBlock* bb){
    block = bb;
}

bool IRBuilder::terminated(){
    return terminator(block)!=nullptr;
}

Value* IRBuilder::binary(Opcode op,Value* a,Value* b,string name){
    Value* x = new_inst(op,IRType::I32);
    x->name = unique_name(func,name);
    add_operand(x,a);
    add_operand(x,b);
    return append(this,x);
}

Value* IRBuilder::icmp(ICmpPred pred,Value* a,Value* b,string name){
    Value* x = new_inst(Opcode::ICMP,IRType::I1);
    x->name = unique_name(func,name);
    x->pred = pred;
    add_operand(x,a);
    add_operand(x,b);
    return append(this,x);
}

Value* IRBuilder::zext(Value* v,string name){
    Value* x = new_inst(Opcode::ZEXT,IRType::I32);
    x->name = unique_name(func,name);
    add_operand(x,v);
    return append(this,x);
}

Value* IRBuilder::createEntryAlloca(string name){
    Value* x = new_inst(Opcode::ALLOCA,IRType::PTR);
    x->name = unique_name(func,name);
    BasicBlock* entry = func->blocks[0];
    x->parent = entry;
    //放在入口块已有的 alloca 后面, 保持声明顺序
    int i = 0;
    while(i<(int)entry->insts.size()&&entry->insts[i]->op==Opcode::ALLOCA) i++;
    entry->insts.insert(entry->insts.begin()+i,x);
    return x;
}

Value* IRBuilder::load(Value* ptr,string name){
    Value* x = new_inst(Opcode::LOAD,IRType::I32);
    x->name = unique_name(func,name);
    add_operand(x,ptr);
    return append(this,x);
}

void IRBuilder::store(Value* v,Value* ptr){
    Value* x = new_inst(Opcode::STORE,IRType::VOID);
    add_operand(x,v);
    add_operand(x,ptr);
    append(this,x);
}

void IRBuilder::br(BasicBlock* target){
    Value* x = new_inst(Opcode::BR,IRType::VOID);
    x->blocks.push_back(target);
    append(this,x);
}

void IRBuilder::condBr(Value* cond,BasicBlock* if_true,BasicBlock* if_false){
    Value* x = new_inst(Opcode::CONDBR,IRType::VOID);
    add_operand(x,cond);
    x->blocks.push_back(if_true);
    x->blocks.push_back(if_false);
    append(this,x);
}

void IRBuilder::ret(Value* v){
    Value* x = new_inst(Opcode::RET,IRType::VOID);
    if(v!=nullptr) add_operand(x,v);
    append(this,x);
}

Value* IRBuilder::call(Function* callee,vector<Value*> args,string name){
    Value* x = new_inst(Opcode::CALL,callee->ret_type);
    x->callee = callee;
    if(callee->ret_type!=IRType::VOID) x->name = unique_name(func,name);
    for(Value* a:args) add_operand(x,a);
    return append(this,x);
}

Value* IRBuilder::phi(BasicBlock* bb,string name){
    Value* x = new_inst(Opcode::PHI,IRType::I32);
    x->name = unique_name(func,name);
    x->parent = bb;
    bb->insts.insert(bb->insts.begin(),x);
    return x;
}

void IRBuilder::addIncoming(Value* phi,Value* v,BasicBlock* from){
    add_operand(phi,v);
    phi->blocks.push_back(from);
}

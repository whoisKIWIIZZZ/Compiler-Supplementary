#include "headers/ir.h"
using namespace std;

// ---------------------------------------------------------------- 创建

Module* new_module(){
    return new Module;
}

Function* add_function(Module* m,string name,IRType ret_type,vector<string> param_names,bool is_declare){
    Function* f = new Function;
    f->name = name;
    f->ret_type = ret_type;
    f->is_declare = is_declare;
    for(string& pn:param_names){
        Value* a = new Value;
        a->kind = ValueKind::ARG;
        a->type = IRType::I32;
        a->parent_func = f;
        a->name = is_declare ? pn : unique_name(f,pn);
        f->args.push_back(a);
    }
    m->funcs.push_back(f);
    return f;
}

Function* find_function(Module* m,string name){
    for(Function* f:m->funcs) if(f->name==name) return f;
    return nullptr;
}

BasicBlock* add_block(Function* f,string name){
    BasicBlock* bb = new BasicBlock;
    bb->name = unique_name(f,name);
    bb->parent = f;
    f->blocks.push_back(bb);
    return bb;
}

Value* const_i32(int v){
    Value* c = new Value;
    c->kind = ValueKind::CONST;
    c->type = IRType::I32;
    c->const_val = v;
    return c;
}

string unique_name(Function* f,string hint){
    if(hint.empty()){
        while(true){
            string s = "t"+to_string(f->tmp_count++);
            if(f->used_names.count(s)==0){f->used_names[s]=0; return s;}
        }
    }
    if(f->used_names.count(hint)==0){f->used_names[hint]=0; return hint;}
    while(true){
        int k = ++f->used_names[hint];
        string s = hint+"."+to_string(k);
        if(f->used_names.count(s)==0){f->used_names[s]=0; return s;}
    }
}

// ---------------------------------------------------------------- 修改

// 从 v 的 users 里去掉一次 inst
void remove_user(Value* v,Value* inst){
    for(int i=0;i<(int)v->users.size();i++){
        if(v->users[i]==inst){
            v->users.erase(v->users.begin()+i);
            return;
        }
    }
}

void add_operand(Value* inst,Value* v){
    inst->ops.push_back(v);
    v->users.push_back(inst);
}

void set_operand(Value* inst,int i,Value* v){
    remove_user(inst->ops[i],inst);
    inst->ops[i] = v;
    v->users.push_back(inst);
}

void replace_all_uses_with(Value* from,Value* to){
    vector<Value*> us = from->users;   //先拷一份, 下面会改 from->users
    for(Value* u:us){
        for(int i=0;i<(int)u->ops.size();i++){
            if(u->ops[i]==from) set_operand(u,i,to);
        }
    }
}

void erase_inst(Value* inst){
    for(Value* v:inst->ops) remove_user(v,inst);
    inst->ops.clear();
    BasicBlock* bb = inst->parent;
    if(bb==nullptr) return;
    for(int i=0;i<(int)bb->insts.size();i++){
        if(bb->insts[i]==inst){
            bb->insts.erase(bb->insts.begin()+i);
            break;
        }
    }
    inst->parent = nullptr;
}

bool is_terminator(Value* inst){
    return inst->kind==ValueKind::INST&&(inst->op==Opcode::BR||inst->op==Opcode::CONDBR||inst->op==Opcode::RET);
}

Value* terminator(BasicBlock* bb){
    if(bb->insts.empty()) return nullptr;
    Value* last = bb->insts.back();
    return is_terminator(last) ? last : nullptr;
}

vector<BasicBlock*> successors(BasicBlock* bb){
    Value* t = terminator(bb);
    if(t==nullptr||t->op==Opcode::RET) return {};
    vector<BasicBlock*> res;
    for(BasicBlock* b:t->blocks){
        bool dup = false;
        for(BasicBlock* x:res) if(x==b) dup = true;
        if(!dup) res.push_back(b);
    }
    return res;
}

vector<BasicBlock*> predecessors(BasicBlock* bb){
    vector<BasicBlock*> res;
    for(BasicBlock* b:bb->parent->blocks){
        for(BasicBlock* s:successors(b)){
            if(s==bb){res.push_back(b); break;}
        }
    }
    return res;
}

// ---------------------------------------------------------------- 打印

string type_str(IRType t){
    switch(t){
        case IRType::VOID: return "void";
        case IRType::I1: return "i1";
        case IRType::I32: return "i32";
        case IRType::PTR: return "ptr";
    }
    return "?";
}

// 操作数: 常量直接写数字, 其他写 %名字
string val_str(Value* v){
    if(v->kind==ValueKind::CONST) return to_string(v->const_val);
    return "%"+v->name;
}

string op_str(Opcode op){
    switch(op){
        case Opcode::ADD: return "add";
        case Opcode::SUB: return "sub";
        case Opcode::MUL: return "mul";
        case Opcode::SDIV: return "sdiv";
        case Opcode::SREM: return "srem";
        default: return "?";
    }
}

string pred_str(ICmpPred p){
    switch(p){
        case ICmpPred::EQ: return "eq";
        case ICmpPred::NE: return "ne";
        case ICmpPred::SLT: return "slt";
        case ICmpPred::SGT: return "sgt";
        case ICmpPred::SLE: return "sle";
        case ICmpPred::SGE: return "sge";
    }
    return "?";
}

void print_inst(Value* x,ostream& out){
    out<<"  ";
    switch(x->op){
        case Opcode::ADD: case Opcode::SUB: case Opcode::MUL: case Opcode::SDIV: case Opcode::SREM:
            out<<"%"<<x->name<<" = "<<op_str(x->op)<<" i32 "<<val_str(x->ops[0])<<", "<<val_str(x->ops[1]);
            break;
        case Opcode::ICMP:
            out<<"%"<<x->name<<" = icmp "<<pred_str(x->pred)<<" i32 "<<val_str(x->ops[0])<<", "<<val_str(x->ops[1]);
            break;
        case Opcode::ZEXT:
            out<<"%"<<x->name<<" = zext i1 "<<val_str(x->ops[0])<<" to i32";
            break;
        case Opcode::ALLOCA:
            out<<"%"<<x->name<<" = alloca i32";
            break;
        case Opcode::LOAD:
            out<<"%"<<x->name<<" = load i32, ptr "<<val_str(x->ops[0]);
            break;
        case Opcode::STORE:
            out<<"store i32 "<<val_str(x->ops[0])<<", ptr "<<val_str(x->ops[1]);
            break;
        case Opcode::BR:
            out<<"br label %"<<x->blocks[0]->name;
            break;
        case Opcode::CONDBR:
            out<<"br i1 "<<val_str(x->ops[0])<<", label %"<<x->blocks[0]->name<<", label %"<<x->blocks[1]->name;
            break;
        case Opcode::RET:
            if(x->ops.empty()) out<<"ret void";
            else out<<"ret i32 "<<val_str(x->ops[0]);
            break;
        case Opcode::CALL:
            if(x->type!=IRType::VOID) out<<"%"<<x->name<<" = ";
            out<<"call "<<type_str(x->type)<<" @"<<x->callee->name<<"(";
            for(int i=0;i<(int)x->ops.size();i++){
                if(i>0) out<<", ";
                out<<"i32 "<<val_str(x->ops[i]);
            }
            out<<")";
            break;
        case Opcode::PHI:
            out<<"%"<<x->name<<" = phi i32 ";
            for(int i=0;i<(int)x->ops.size();i++){
                if(i>0) out<<", ";
                out<<"[ "<<val_str(x->ops[i])<<", %"<<x->blocks[i]->name<<" ]";
            }
            break;
    }
    out<<"\n";
}

void print_module(Module* m,ostream& out){
    out<<"target triple = \""<<m->target_triple<<"\"\n";
    for(Function* f:m->funcs){
        out<<"\n"<<(f->is_declare ? "declare " : "define ")<<type_str(f->ret_type)<<" @"<<f->name<<"(";
        for(int i=0;i<(int)f->args.size();i++){
            if(i>0) out<<", ";
            out<<"i32";
            if(!f->is_declare) out<<" %"<<f->args[i]->name;
        }
        out<<")";
        if(f->is_declare){out<<"\n"; continue;}
        out<<" {\n";
        for(int i=0;i<(int)f->blocks.size();i++){
            BasicBlock* bb = f->blocks[i];
            if(i>0) out<<"\n";
            out<<bb->name<<":\n";
            for(Value* x:bb->insts) print_inst(x,out);
        }
        out<<"}\n";
    }
}

// ---------------------------------------------------------------- 检查

bool verify_module(Module* m,ostream& err){
    bool ok = true;
    for(Function* f:m->funcs){
        if(f->is_declare) continue;
        if(f->blocks.empty()){err<<"@"<<f->name<<": no blocks\n"; ok=false; continue;}
        for(int bi=0;bi<(int)f->blocks.size();bi++){
            BasicBlock* bb = f->blocks[bi];
            string where = "@"+f->name+" %"+bb->name+": ";
            if(terminator(bb)==nullptr){err<<where<<"block does not end with br/ret\n"; ok=false;}
            bool phi_area = true;          //开头连续的 phi
            bool alloca_area = (bi==0);    //入口块开头连续的 alloca
            for(int i=0;i<(int)bb->insts.size();i++){
                Value* x = bb->insts[i];
                if(x->parent!=bb){err<<where<<"inst parent is wrong\n"; ok=false;}
                if(is_terminator(x)&&i+1!=(int)bb->insts.size()){err<<where<<"terminator in the middle\n"; ok=false;}
                if(x->op==Opcode::PHI){
                    if(!phi_area){err<<where<<"phi not at block start\n"; ok=false;}
                }else phi_area = false;
                if(x->op==Opcode::ALLOCA){
                    if(!alloca_area){err<<where<<"alloca not at entry block start\n"; ok=false;}
                }else alloca_area = false;
            }
        }
    }
    return ok;
}

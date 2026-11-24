// IRBuilder: 往"当前基本块"末尾追加指令的小工具. IR 生成要用它; 后端和优化的同学
// 也可以用它手写 IR 做测试, 不用等 IR 生成写完.
//
// 用法:
//   IRBuilder b;
//   b.module = m;  b.func = f;
//   b.setBlock(add_block(f, "entry"));
//   Value* x = b.createEntryAlloca("x");
//   b.store(const_i32(1), x);
//   b.ret(b.load(x));
//
// 注意: 当前块已经有终结指令 (return / break / continue 之后) 时不要再追加,
//       先用 terminated() 判断 (网页 5.4 节最后一段).
#pragma once

#include <string>
#include <vector>

#include "ir.h"
using namespace std;

struct IRBuilder {
    Module* module = nullptr;
    Function* func = nullptr;
    BasicBlock* block = nullptr;      // 当前块, 新指令追加到它末尾

    void setBlock(BasicBlock* bb);    // 网页里的 emitLabel / selectBlock
    bool terminated();                // 当前块是否已经以 br / ret 结尾

    // name 是结果的名字提示, 可以不给; 实际名字由 unique_name 决定.
    Value* binary(Opcode op, Value* a, Value* b, string name = "");    // ADD SUB MUL SDIV SREM
    Value* icmp(ICmpPred pred, Value* a, Value* b, string name = "");  // 结果 i1
    Value* zext(Value* v, string name = "");                           // i1 -> i32

    // 在入口块开头 (而不是当前块) 放一条 alloca, 循环里声明的变量也不会重复分配.
    Value* createEntryAlloca(string name);
    Value* load(Value* ptr, string name = "");
    void store(Value* v, Value* ptr);

    void br(BasicBlock* target);
    void condBr(Value* cond, BasicBlock* if_true, BasicBlock* if_false);
    void ret(Value* v);               // v 为 nullptr 时是 ret void

    // 实参按 args 的顺序 (也就是源码从左到右); void 函数的 call 没有名字.
    Value* call(Function* callee, vector<Value*> args, string name = "");

    // phi 放在 bb 开头 (不是当前块), 之后用 addIncoming 补来源. 第五部分的优化 pass 会用到.
    Value* phi(BasicBlock* bb, string name = "");
    void addIncoming(Value* phi, Value* v, BasicBlock* from);
};

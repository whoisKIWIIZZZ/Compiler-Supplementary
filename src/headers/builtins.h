/*  内建函数表: 语义检查、形状推导、代码生成三处共用同一份签名.
    新增算子时在 builtins.cpp 加一行, 再到 shape_rules.cpp 写形状规则. */
#pragma once

#include <string>
#include <vector>
using namespace std;

// clang-format off
enum class BuiltinId {
    ELEMENTWISE,                        // 逐元素函数, 形状不变
    SOFTMAX,                            // softmax / argsort: 形状不变, 但要检查轴
    SCALAR,                             // 标量数学函数
    REDUCE, REDUCE_ALL,                 // 沿一个轴 / 全部元素聚合
    TRANSPOSE, RESHAPE, FLATTEN, CONCAT, SLICE, SIZE,
    CONV2D, POOL2D,
    EMBEDDING, CROSS_ENTROPY, EQUAL, ITEM,
    TAKE, REPLACE,                      // 按下标取出 / 替换若干行
    RESIZE,                             // 双线性缩放
    CREATE,                             // zeros / ones / randn / rand / arange
    RANDINT,
    LOAD,                               // 从数据目录读一个张量
    IMAGES, LABELS,                     // 数据集读取
    UPDATE,                             // sgd / adam
    RESTORE,                            // 改变权重或优化器状态, 但不需要损失
    OUTPUT,                             // 写文件
    PRINT,
};
// clang-format on

/*  一个内建函数的签名.

    params 每个字符代表一个形参:
      T 浮点张量, I 下标张量, A 两种张量都行, i 整数, f 浮点数, S 形状列表, s 字符串.
    result 的取值:
      T, I, i, f 同上, v 无返回值, 0 与第一个实参类型相同.
    python 是生成代码的模板: {k} 换成第 k 个操作数, {*k} 换成从第 k 个起的逗号列表. */
struct Builtin {
    string name;
    BuiltinId id;
    string params;
    char result;
    bool pure;  // 没有副作用且结果只依赖实参, 可以被 CSE 与 DCE 处理
    string python;
};

/* 按名字取全部重载, 没有这个名字时返回空表. */
vector<const Builtin*> find_builtins(const string& name);

bool is_builtin(const string& name);

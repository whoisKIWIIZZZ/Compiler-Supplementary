#include "headers/builtins.h"
using namespace std;

// clang-format off
const vector<Builtin> builtin_table = {
    {"relu",          BuiltinId::ELEMENTWISE,   "T",    'T', true, "torch.relu({0})"},
    {"gelu",          BuiltinId::ELEMENTWISE,   "T",    'T', true, "F.gelu({0})"},
    {"tanh",          BuiltinId::ELEMENTWISE,   "T",    'T', true, "torch.tanh({0})"},
    {"sigmoid",       BuiltinId::ELEMENTWISE,   "T",    'T', true, "torch.sigmoid({0})"},
    {"layer_norm",    BuiltinId::ELEMENTWISE,   "T",    'T', true, "rt.layer_norm({0})"},
    {"exp",           BuiltinId::ELEMENTWISE,   "T",    'T', true, "torch.exp({0})"},
    {"log",           BuiltinId::ELEMENTWISE,   "T",    'T', true, "torch.log({0})"},
    {"sqrt",          BuiltinId::ELEMENTWISE,   "T",    'T', true, "torch.sqrt({0})"},
    {"exp",           BuiltinId::SCALAR,        "f",    'f', true, "math.exp({0})"},
    {"log",           BuiltinId::SCALAR,        "f",    'f', true, "math.log({0})"},
    {"sqrt",          BuiltinId::SCALAR,        "f",    'f', true, "math.sqrt({0})"},
    {"softmax",       BuiltinId::SOFTMAX,       "Ti",   'T', true, "torch.softmax({0}, {1})"},
    {"sum",           BuiltinId::REDUCE_ALL,    "T",    'T', true, "{0}.sum()"},
    {"sum",           BuiltinId::REDUCE,        "Ti",   'T', true, "{0}.sum({1})"},
    {"mean",          BuiltinId::REDUCE_ALL,    "T",    'T', true, "{0}.mean()"},
    {"mean",          BuiltinId::REDUCE,        "Ti",   'T', true, "{0}.mean({1})"},
    {"argmax",        BuiltinId::REDUCE,        "Ti",   'I', true, "{0}.argmax({1})"},
    {"transpose",     BuiltinId::TRANSPOSE,     "Aii",  '0', true, "{0}.transpose({1}, {2})"},
    {"reshape",       BuiltinId::RESHAPE,       "AS",   '0', true, "{0}.reshape([{*1}])"},
    {"flatten",       BuiltinId::FLATTEN,       "Ai",   '0', true, "{0}.flatten({1})"},
    {"concat",        BuiltinId::CONCAT,        "TTi",  'T', true, "torch.cat([{0}, {1}], {2})"},
    {"slice",         BuiltinId::SLICE,         "Aiii", '0', true, "rt.slice({0}, {1}, {2}, {3})"},
    {"size",          BuiltinId::SIZE,          "Ai",   'i', true, "{0}.shape[{1}]"},
    {"conv2d",        BuiltinId::CONV2D,        "TTii", 'T', true, "rt.conv2d({0}, {1}, {2}, {3})"},
    {"max_pool2d",    BuiltinId::POOL2D,        "Tii",  'T', true, "F.max_pool2d({0}, {1}, {2})"},
    {"avg_pool2d",    BuiltinId::POOL2D,        "Tii",  'T', true, "F.avg_pool2d({0}, {1}, {2})"},
    {"embedding",     BuiltinId::EMBEDDING,     "TI",   'T', true, "F.embedding({1}, {0})"},
    {"cross_entropy", BuiltinId::CROSS_ENTROPY, "TI",   'T', true, "F.cross_entropy({0}, {1})"},
    {"equal",         BuiltinId::EQUAL,         "II",   'T', true, "({0} == {1}).float()"},
    {"item",          BuiltinId::ITEM,          "T",    'f', true, "{0}.item()"},
    {"zeros",         BuiltinId::CREATE,        "S",    'T', true, "rt.zeros([{*0}])"},
    {"ones",          BuiltinId::CREATE,        "S",    'T', true, "rt.ones([{*0}])"},
    {"randn",         BuiltinId::CREATE,        "S",    'T', false, "rt.randn([{*0}])"},
    {"train_images",  BuiltinId::IMAGES,        "ii",   'T', true, "rt.images('train', {0}, {1})"},
    {"train_labels",  BuiltinId::LABELS,        "ii",   'I', true, "rt.labels('train', {0}, {1})"},
    {"test_images",   BuiltinId::IMAGES,        "ii",   'T', true, "rt.images('test', {0}, {1})"},
    {"test_labels",   BuiltinId::LABELS,        "ii",   'I', true, "rt.labels('test', {0}, {1})"},
    {"sgd",           BuiltinId::UPDATE,        "Tf",   'v', false, "rt.sgd({0}, {1})"},
    {"adam",          BuiltinId::UPDATE,        "Tf",   'v', false, "rt.adam({0}, {1})"},
    {"print",         BuiltinId::PRINT,         "",     'v', false, "rt.show({*0})"},
};
// clang-format on

vector<const Builtin*> find_builtins(const string& name) {
    vector<const Builtin*> found;
    for (const Builtin& builtin : builtin_table) {
        if (builtin.name == name) {
            found.push_back(&builtin);
        }
    }
    return found;
}

bool is_builtin(const string& name) {
    return !find_builtins(name).empty();
}

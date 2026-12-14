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
    {"sin",           BuiltinId::ELEMENTWISE,   "T",    'T', true, "torch.sin({0})"},
    {"cos",           BuiltinId::ELEMENTWISE,   "T",    'T', true, "torch.cos({0})"},
    {"abs",           BuiltinId::ELEMENTWISE,   "T",    'T', true, "torch.abs({0})"},
    {"positive",      BuiltinId::ELEMENTWISE,   "T",    'T', true, "({0} > 0).float()"},
    {"detach",        BuiltinId::ELEMENTWISE,   "T",    'T', true, "{0}.detach()"},
    {"unit_grad",     BuiltinId::ELEMENTWISE,   "T",    'T', true, "rt.unit_grad({0})"},
    {"softmax",       BuiltinId::SOFTMAX,       "Ti",   'T', true, "torch.softmax({0}, {1})"},
    {"argsort",       BuiltinId::SOFTMAX,       "Ti",   'I', true, "{0}.argsort({1})"},
    {"sum",           BuiltinId::REDUCE_ALL,    "T",    'T', true, "{0}.sum()"},
    {"sum",           BuiltinId::REDUCE,        "Ti",   'T', true, "{0}.sum({1})"},
    {"mean",          BuiltinId::REDUCE_ALL,    "T",    'T', true, "{0}.mean()"},
    {"mean",          BuiltinId::REDUCE,        "Ti",   'T', true, "{0}.mean({1})"},
    {"max",           BuiltinId::REDUCE,        "Ti",   'T', true, "{0}.max({1}).values"},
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
    {"take_rows",     BuiltinId::TAKE,          "TI",   'T', true, "rt.take_rows({0}, {1})"},
    {"replace_rows",  BuiltinId::REPLACE,       "TIT",  'T', true, "{0}.index_copy(0, {1}, {2})"},
    {"resize",        BuiltinId::RESIZE,        "Tii",  'T', true, "rt.resize({0}, {1}, {2})"},
    {"cross_entropy", BuiltinId::CROSS_ENTROPY, "TI",   'T', true, "F.cross_entropy({0}, {1})"},
    {"equal",         BuiltinId::EQUAL,         "II",   'T', true, "({0} == {1}).float()"},
    {"item",          BuiltinId::ITEM,          "T",    'f', true, "{0}.item()"},
    {"zeros",         BuiltinId::CREATE,        "S",    'T', true, "rt.zeros([{*0}])"},
    {"ones",          BuiltinId::CREATE,        "S",    'T', true, "rt.ones([{*0}])"},
    {"randn",         BuiltinId::CREATE,        "S",    'T', false, "rt.randn([{*0}])"},
    {"rand",          BuiltinId::CREATE,        "S",    'T', false, "torch.rand([{*0}], device=rt.device)"},
    {"arange",        BuiltinId::CREATE,        "i",    'T', true, "torch.arange({0}, device=rt.device).float()"},
    {"randint",       BuiltinId::RANDINT,       "ii",   'i', false, "int(torch.randint({0}, {1}, ()))"},
    {"load",          BuiltinId::LOAD,          "sS",   'T', false, "rt.read_tensor({0}, [{*1}])"},
    {"save",          BuiltinId::OUTPUT,        "sT",   'v', false, "rt.write_tensor({0}, {1})"},
    {"save_weights",  BuiltinId::OUTPUT,        "s",    'v', false, "rt.save_weights({0})"},
    {"load_weights",  BuiltinId::RESTORE,       "s",    'v', false, "rt.load_weights({0})"},
    {"adam_reset",    BuiltinId::RESTORE,       "",     'v', false, "rt.moments.clear()"},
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

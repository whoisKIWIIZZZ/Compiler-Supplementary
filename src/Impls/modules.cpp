#include "headers/modules.h"
#include "headers/lexer.h"
#include "headers/parser.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>

namespace {
namespace fs = std::filesystem;

struct FileUnit {
    Unit* ast;
    vector<size_t> deps; // 与 ast->imports 一一对应
    map<string, string> globals;
};

// 以规范路径作缓存键, DFS 活动栈同时用于输出完整依赖环.
class Loader {
    SourceManager& sources;
    Diagnostics& diags;
    map<fs::path, size_t> ids;
    vector<FileUnit> files;
    vector<size_t> stack, order;
    string prefix = "_ttm";

    bool visit(size_t id, const vector<Token>& tokens) {
        for (const Token& t : tokens) {
            while (t.lexeme.rfind(prefix, 0) == 0)
                prefix += "_";
        }
        Unit* u = parse_token_sequence(tokens, diags);
        if (diags.has_errors()) return false;
        files.push_back({u, {}, {}});
        stack.push_back(id);
        for (const Import& imp : u->imports) {
            error_code ec;
            fs::path path =
                fs::canonical(fs::path(sources.files[id].name).parent_path() / imp.path, ec);
            if (ec || !fs::is_regular_file(path, ec) || imp.path.empty()) {
                diags.report_error(imp.loc, "无法打开模块: " + imp.path);
                return false;
            }
            auto [it, fresh] = ids.emplace(path, files.size());
            size_t child = it->second;
            files[id].deps.push_back(child);
            if (fresh) {
                ifstream in(path, ios::binary);
                if (!in) {
                    diags.report_error(imp.loc, "无法读取模块: " + imp.path);
                    return false;
                }
                sources.files.push_back(
                    {path.string(), string(istreambuf_iterator<char>(in), {})});
                if (!visit(child, tokenize(sources.files[child].text, diags, child))) return false;
            } else if (find(stack.begin(), stack.end(), child) != stack.end()) {
                string chain;
                for (size_t v : stack)
                    chain += sources.files[v].name + " -> ";
                diags.report_error(imp.loc, "循环模块依赖: " + chain + sources.files[child].name);
                return false;
            }
        }
        stack.pop_back();
        order.push_back(id);
        return true;
    }

  public:
    Loader(SourceManager& s, Diagnostics& d) : sources(s), diags(d) {}

    Unit* load(const vector<Token>& tokens, ostream* deps);
};

// ToyTensor 不允许局部声明遮蔽全局名. 仅对已绑定的全局引用改名,
// 不改变局部变量、隐式维度、成员或字符串, 后续各阶段仍只消费一个 Unit.
class Resolver {
    Diagnostics& diags;
    FileUnit& file;
    map<string, FileUnit*> aliases;
    map<string, string> names;
    string prefix;
    size_t id;

    void declare(string& name, SourceLoc loc, bool entry = false) {
        if (is_builtin(name) || names.count(name)) {
            diags.report_error(loc, "名字冲突: " + name);
            return;
        }
        string symbol = entry ? name : prefix + name;
        file.globals[name] = names[name] = symbol;
        name = symbol;
    }

    void local(const string& name, SourceLoc loc) {
        if (names.count(name) || aliases.count(name))
            diags.report_error(loc, "局部声明与模块名字冲突: " + name);
    }

    string exported(FileUnit& dep, const string& name, SourceLoc loc) {
        if (!dep.globals.count(name)) diags.report_error(loc, "模块中没有定义 " + name);
        else if (!dep.ast->exports.count(name))
            diags.report_error(loc, "无法访问私有成员 " + name);
        else return dep.globals.at(name);
        return name;
    }

    void ref(string& name, SourceLoc loc) {
        auto pos = name.find("::");
        if (pos != string::npos) {
            string alias = name.substr(0, pos);
            if (!aliases.count(alias)) diags.report_error(loc, "未知模块别名: " + alias);
            else name = exported(*aliases.at(alias), name.substr(pos + 2), loc);
        } else if (names.count(name)) name = names.at(name);
        else if (id && name == "main") diags.report_error(loc, "依赖模块不能引用入口 main");
    }

    void expr(Expression* e) {
        if (!e) return;
        if (e->kind == ExpKind::VARIABLE || e->kind == ExpKind::CALL) ref(e->name, e->loc);
        expr(e->lhs);
        expr(e->rhs);
        for (auto* a : e->args)
            expr(a);
    }

    void spec(TypeSpec& t) {
        for (auto* d : t.dims)
            expr(d);
    }

    void stmt(Statement* s) {
        if (!s) return;
        if (s->kind == StatementKind::DECL) local(s->name, s->loc);
        if (s->kind == StatementKind::ASSIGN) ref(s->name, s->loc);
        spec(s->spec);
        expr(s->expr);
        expr(s->cond);
        for (auto* sub : s->stmts)
            stmt(sub);
        stmt(s->then_stmt);
        stmt(s->else_stmt);
        stmt(s->body);
    }

    void func(Func* f) {
        spec(f->ret);
        for (auto& p : f->params) {
            local(p.name, p.loc);
            spec(p.spec);
        }
        stmt(f->body);
    }

    void instance(Instance* i) {
        ref(i->layer, i->layer_loc);
        for (auto* a : i->args)
            expr(a);
    }

  public:
    Resolver(Diagnostics& d, FileUnit& f, string p, size_t n)
        : diags(d), file(f), prefix(p), id(n) {}

    void link(vector<FileUnit>& files, Unit& out) {
        Unit& u = *file.ast;
        for (auto* f : u.funcs) {
            if (id && f->name == "main") diags.report_error(f->loc, "只有根模块可以定义 main");
            declare(f->name, f->loc, !id && f->name == "main");
        }
        for (auto* c : u.consts)
            declare(c->name, c->loc);
        for (auto* l : u.layers)
            declare(l->name, l->loc);
        for (auto* i : u.instances)
            declare(i->name, i->loc);
        for (size_t k = 0; k < u.imports.size(); ++k) {
            auto& imp = u.imports[k];
            auto& dep = files[file.deps[k]];
            auto bind = [&](const string& n) {
                if (names.count(n) || aliases.count(n) || is_builtin(n))
                    diags.report_error(imp.loc, "导入名冲突: " + n);
                else if (!imp.alias.empty()) aliases[n] = &dep;
                else names[n] = exported(dep, n, imp.loc);
            };
            if (!imp.alias.empty()) bind(imp.alias);
            for (auto& n : imp.names)
                bind(n);
        }
        for (auto* c : u.consts) {
            expr(c->expr);
            out.consts.push_back(c);
        }
        for (auto* l : u.layers) {
            for (auto& d : l->dims)
                local(d.name, d.loc);
            for (auto* w : l->weights) {
                local(w->name, w->loc);
                spec(w->spec);
                expr(w->scale);
            }
            for (auto* i : l->instances) {
                local(i->name, i->loc);
                instance(i);
            }
            for (auto* f : l->methods)
                func(f);
            out.layers.push_back(l);
        }
        for (auto* i : u.instances) {
            instance(i);
            out.instances.push_back(i);
        }
        for (auto* f : u.funcs) {
            func(f);
            out.funcs.push_back(f);
        }
    }
};

Unit* Loader::load(const vector<Token>& tokens, ostream* deps) {
    error_code ec;
    auto path = fs::canonical(sources.files[0].name, ec);
    if (!ec) ids[path] = 0;
    if (!visit(0, tokens)) return nullptr;
    if (files.size() == 1 && none_of(tokens.begin(), tokens.end(),
                                     [](const Token& t) { return t.kind == TokKind::Scope; })) {
        if (deps) *deps << sources.files[0].name << ":\n";
        return files[0].ast;
    }
    if (files.size() > 1) sources.symbol_prefix = prefix;
    Unit* result = new Unit;
    for (size_t id : order) {
        if (deps) {
            *deps << sources.files[id].name << ":";
            for (auto child : files[id].deps)
                *deps << " " << sources.files[child].name;
            *deps << '\n';
        }
        string tag = files.size() == 1 ? "" : prefix + to_string(id) + "_";
        Resolver(diags, files[id], tag, id).link(files, *result);
    }
    return result;
}
} // namespace

Unit* load_program(SourceManager& sources, const vector<Token>& tokens, Diagnostics& diags,
                   ostream* deps) {
    return Loader(sources, diags).load(tokens, deps);
}

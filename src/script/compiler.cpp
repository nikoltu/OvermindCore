#include <cctype>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "omc/script/program.hpp"

namespace omc::script {

namespace {

struct CompileError : std::runtime_error {
    int line;
    CompileError(const std::string& m, int l) : std::runtime_error(m), line(l) {}
};

struct LocalVar {
    int type = 0;
    int offset = 0;
};

constexpr int kTypeNull = 7;

bool old_implicit_protos() {
    static const bool v = [] {
        const char* e = std::getenv("OMC_IMPLICIT_PROTO_OLD");
        return e && *e && *e != '0';
    }();
    return v;
}

struct ImplicitProto {
    const char* name;
    const char* ret;
    std::vector<const char*> params;
};

const ImplicitProto* implicit_proto(const std::string& name) {
    static const std::vector<ImplicitProto> table = {
        {"DataTableInstanceSetInt", "void", {"int", "string", "int"}},
        {"DataTableInstanceGetInt", "int", {"int", "string"}},
        {"UnitLootDropPoint", "void", {"int", "point", "string", "int"}},
        {"UnitSetInfoButtonTooltip", "void", {"unit", "string", "text"}},
        {"UnitClearInfoButtonTooltip", "void", {"unit", "string"}},
        {"StringToDateTime", "datetime", {"string"}},
    };
    if (old_implicit_protos()) return nullptr;
    for (const ImplicitProto& p : table)
        if (name == p.name) return &p;
    return nullptr;
}

class Compiler {
  public:
    explicit Compiler(Program& p) : p_(p) {
        add_type({TypeKind::Void, "void"});
        add_type({TypeKind::Int, "int"});
        add_type({TypeKind::Fixed, "fixed"});
        add_type({TypeKind::Bool, "bool"});
        add_type({TypeKind::String, "string"});
        add_type({TypeKind::Text, "text"});
        add_type({TypeKind::FuncRef, "funcref"});
        add_type({TypeKind::Handle, "null"});
    }

    void run(const std::vector<const SourceFile*>& files, std::vector<std::string>& errors) {
        struct Item {
            const SourceFile* file;
            const Decl* decl;
        };
        std::vector<Item> items;
        for (const SourceFile* f : files)
            for (const Decl& d : f->decls)
                if (d.kind != DeclKind::Include) items.push_back({f, &d});

        for (const Item& it : items) {
            file_ = it.file->path;
            try {
                declare(*it.decl);
            } catch (const CompileError& e) {
                errors.push_back(file_ + ":" + std::to_string(e.line) + ": " + e.what());
            }
        }

        FunctionInfo init;
        init.name = "__globals_init";
        init.defined = true;
        p_.functions.push_back(std::move(init));
        p_.init_function = int(p_.functions.size()) - 1;

        for (const Item& it : items) {
            file_ = it.file->path;
            const Decl& d = *it.decl;
            try {
                if (d.kind == DeclKind::Var && d.init) {
                    begin_function(p_.init_function);
                    const int g = lookup_global(d.name);
                    const GlobalInfo& gi = p_.globals[std::size_t(g)];
                    const int t = expr(*d.init);
                    convert(t, gi.type);
                    emit(Op::StoreG, gi.offset, 0, d.line);
                    end_function_keep();
                } else if (d.kind == DeclKind::Function && d.body) {
                    compile_function(d);
                }
            } catch (const CompileError& e) {
                errors.push_back(file_ + ":" + std::to_string(e.line) + ": " + e.what());
                if (cur_ >= 0) end_function_keep();
            }
        }
        begin_function(p_.init_function);
        emit(Op::Ret, 0, 0, 0);
        end_function_keep();
    }

  private:
    int add_type(TypeInfo t) {
        if (t.kind == TypeKind::Array) t.size = p_.types[std::size_t(t.elem)].size * t.count;
        else if (t.kind == TypeKind::Struct) t.size = p_.structs[std::size_t(t.struct_id)].size;
        else t.size = 1;
        p_.types.push_back(t);
        return int(p_.types.size()) - 1;
    }

    int intern(TypeKind k, const std::string& name, int elem = -1, int count = 0, int sid = -1) {
        for (std::size_t i = 0; i < p_.types.size(); ++i) {
            const TypeInfo& t = p_.types[i];
            if (t.kind == k && t.name == name && t.elem == elem && t.count == count && t.struct_id == sid)
                return int(i);
        }
        TypeInfo t;
        t.kind = k;
        t.name = name;
        t.elem = elem;
        t.count = count;
        t.struct_id = sid;
        return add_type(t);
    }

    const TypeInfo& ty(int id) const { return p_.types[std::size_t(id)]; }
    bool scalar(int id) const {
        TypeKind k = ty(id).kind;
        return k != TypeKind::Array && k != TypeKind::Struct;
    }

    int base_type(const std::string& n, int line) {
        if (n == "void") return 0;
        if (n == "int" || n == "byte" || n == "char") return 1;
        if (n == "fixed") return 2;
        if (n == "bool") return 3;
        if (n == "string") return 4;
        if (n == "text") return 5;
        if (n == "funcref") return 6;
        auto td = typedefs_.find(n);
        if (td != typedefs_.end()) return td->second;
        auto st = struct_ids_.find(n);
        if (st != struct_ids_.end()) return intern(TypeKind::Struct, n, -1, 0, st->second);
        (void)line;
        return intern(TypeKind::Handle, n);
    }

    int resolve(const TypeRef& tr) {
        int t = base_type(tr.name, tr.line);
        if (tr.name == "arrayref" || tr.name == "structref") {
            int inner = tr.template_args.empty() ? 1 : base_type(tr.template_args[0], tr.line);
            t = intern(tr.name == "arrayref" ? TypeKind::ArrayRef : TypeKind::StructRef, tr.name, inner);
        }
        for (std::size_t i = tr.dims.size(); i-- > 0;) {
            std::optional<std::int64_t> n = fold(*tr.dims[i]);
            if (!n || *n < 0) throw CompileError("array size is not a constant", tr.line);
            t = intern(TypeKind::Array, "", t, int(*n));
        }
        return t;
    }

    std::optional<std::int64_t> fold(const Expr& e) {
        switch (e.kind) {
            case ExprKind::Int: return parse_int(e.text);
            case ExprKind::Bool: return e.text == "true" ? 1 : 0;
            case ExprKind::Name: {
                auto it = const_ints_.find(file_ + "|" + e.text);
                if (it == const_ints_.end()) it = const_ints_.find(e.text);
                if (it == const_ints_.end()) return std::nullopt;
                return it->second;
            }
            case ExprKind::Unary: {
                auto v = fold(*e.kids[0]);
                if (!v) return v;
                if (e.op == "-") return -*v;
                if (e.op == "~") return ~*v;
                if (e.op == "!") return *v ? 0 : 1;
                return std::nullopt;
            }
            case ExprKind::Binary: {
                auto a = fold(*e.kids[0]);
                auto b = fold(*e.kids[1]);
                if (!a || !b) return std::nullopt;
                const std::string& o = e.op;
                if (o == "+") return std::int32_t(*a + *b);
                if (o == "-") return std::int32_t(*a - *b);
                if (o == "*") return std::int32_t(*a * *b);
                if (o == "/") return *b ? std::optional<std::int64_t>(*a / *b) : std::nullopt;
                if (o == "%") return *b ? std::optional<std::int64_t>(*a % *b) : std::nullopt;
                if (o == "<<") return std::int32_t(std::uint32_t(*a) << (*b & 31));
                if (o == ">>") return std::int32_t(*a) >> (*b & 31);
                if (o == "&") return *a & *b;
                if (o == "|") return *a | *b;
                if (o == "^") return *a ^ *b;
                return std::nullopt;
            }
            default: return std::nullopt;
        }
    }

    static std::int64_t parse_int(const std::string& s) {
        if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
            return std::int32_t(std::strtoull(s.c_str() + 2, nullptr, 16));
        return std::int32_t(std::strtoll(s.c_str(), nullptr, 10));
    }

    static std::int64_t parse_fixed(const std::string& s) {
        std::size_t dot = s.find('.');
        std::int64_t ip = std::strtoll(s.substr(0, dot).c_str(), nullptr, 10);
        std::int64_t frac = 0;
        if (dot != std::string::npos) {
            std::string f = s.substr(dot + 1);
            if (f.size() > 12) f.resize(12);
            std::int64_t num = f.empty() ? 0 : std::strtoll(f.c_str(), nullptr, 10);
            std::int64_t den = 1;
            for (std::size_t i = 0; i < f.size(); ++i) den *= 10;
            frac = (num * 4096 + den / 2) / den;
        }
        return std::int32_t(ip * 4096 + frac);
    }

    std::string skey(bool is_static, const std::string& name) const {
        return is_static ? file_ + "|" + name : name;
    }

    int lookup_global(const std::string& name) const {
        auto it = p_.global_index.find(file_ + "|" + name);
        if (it != p_.global_index.end()) return it->second;
        it = p_.global_index.find(name);
        return it == p_.global_index.end() ? -1 : it->second;
    }

    int lookup_function(const std::string& name) const {
        auto it = p_.function_index.find(file_ + "|" + name);
        if (it != p_.function_index.end()) return it->second;
        it = p_.function_index.find(name);
        return it == p_.function_index.end() ? -1 : it->second;
    }

    void declare(const Decl& d) {
        switch (d.kind) {
            case DeclKind::Struct: {
                StructInfo si;
                si.name = d.name;
                const int sid = int(p_.structs.size());
                struct_ids_[d.name] = sid;
                for (const Param& f : d.fields) {
                    FieldInfo fi;
                    fi.name = f.name;
                    fi.type = resolve(f.type);
                    fi.offset = si.size;
                    si.size += ty(fi.type).size;
                    si.fields.push_back(fi);
                }
                p_.structs.push_back(std::move(si));
                return;
            }
            case DeclKind::Typedef:
                typedefs_[d.name] = resolve(d.type);
                return;
            case DeclKind::Var: {
                const std::string key = skey(d.is_static, d.name);
                if (p_.global_index.count(key)) throw CompileError("global redefined: " + d.name, d.line);
                GlobalInfo g;
                g.name = d.name;
                g.file = file_;
                g.type = resolve(d.type);
                g.offset = p_.global_slots;
                g.is_const = d.is_const;
                g.is_static = d.is_static;
                p_.global_slots += ty(g.type).size;
                p_.global_index[key] = int(p_.globals.size());
                p_.globals.push_back(g);
                if (d.is_const && d.init && ty(g.type).kind == TypeKind::Int) {
                    auto v = fold(*d.init);
                    if (v) const_ints_[key] = *v;
                }
                return;
            }
            case DeclKind::Native: {
                if (p_.native_index.count(d.name)) return;
                NativeInfo n;
                n.name = d.name;
                n.ret = resolve(d.type);
                for (const Param& pr : d.params) n.params.push_back(resolve(pr.type));
                p_.native_index[d.name] = int(p_.natives.size());
                p_.natives.push_back(std::move(n));
                return;
            }
            case DeclKind::Function: {
                const std::string key = skey(d.is_static, d.name);
                auto it = p_.function_index.find(key);
                if (it != p_.function_index.end()) {
                    FunctionInfo& f = p_.functions[std::size_t(it->second)];
                    if (d.body && f.defined) throw CompileError("function redefined: " + d.name, d.line);
                    return;
                }
                FunctionInfo f;
                f.name = d.name;
                f.file = file_;
                f.is_static = d.is_static;
                f.ret = resolve(d.type);
                for (const Param& pr : d.params) f.params.push_back(resolve(pr.type));
                p_.function_index[key] = int(p_.functions.size());
                p_.functions.push_back(std::move(f));
                return;
            }
            default: return;
        }
    }

    void begin_function(int idx) {
        cur_ = idx;
        code_ = &p_.functions[std::size_t(idx)].code;
        lines_ = &p_.functions[std::size_t(idx)].lines;
    }
    void end_function_keep() {
        cur_ = -1;
        code_ = nullptr;
        lines_ = nullptr;
    }

    int emit(Op op, std::int32_t a = 0, std::int32_t b = 0, int line = 0) {
        code_->push_back({op, a, b});
        lines_->push_back(line);
        return int(code_->size()) - 1;
    }
    int here() const { return int(code_->size()); }
    void patch(int at, int target) { (*code_)[std::size_t(at)].a = target; }

    void compile_function(const Decl& d) {
        const int idx = lookup_function(d.name);
        if (idx < 0) throw CompileError("function not declared: " + d.name, d.line);
        FunctionInfo& f = p_.functions[std::size_t(idx)];
        if (f.defined) throw CompileError("function redefined: " + d.name, d.line);
        f.defined = true;
        begin_function(idx);
        scopes_.clear();
        scopes_.emplace_back();
        frame_ = 0;
        ret_type_ = f.ret;
        for (std::size_t i = 0; i < d.params.size(); ++i) {
            scopes_.back()[d.params[i].name] = {f.params[i], frame_};
            frame_ += ty(f.params[i]).size;
        }
        stmt(*d.body);
        if (f.ret == 0) {
            emit(Op::Ret, 0, 0, d.line);
        } else {
            emit(Op::PushNull, 0, 0, d.line);
            emit(Op::RetV, 0, 0, d.line);
        }
        p_.functions[std::size_t(idx)].frame_size = frame_max_ > frame_ ? frame_max_ : frame_;
        frame_max_ = 0;
        end_function_keep();
    }

    const LocalVar* find_local(const std::string& n) const {
        for (std::size_t i = scopes_.size(); i-- > 0;) {
            auto it = scopes_[i].find(n);
            if (it != scopes_[i].end()) return &it->second;
        }
        return nullptr;
    }

    void convert(int from, int to) {
        if (from == 1 && ty(to).kind == TypeKind::Fixed) emit(Op::I2F);
    }

    int type_of(const Expr& e) {
        auto it = type_memo_.find(&e);
        if (it != type_memo_.end()) return it->second;
        const std::size_t n = code_->size();
        const int t = expr(e);
        code_->resize(n);
        lines_->resize(n);
        type_memo_[&e] = t;
        return t;
    }

    void stmt(const Stmt& s) {
        switch (s.kind) {
            case StmtKind::Empty: return;
            case StmtKind::Block:
                scopes_.emplace_back();
                for (const StmtP& k : s.kids) stmt(*k);
                scopes_.pop_back();
                return;
            case StmtKind::Local: {
                LocalVar lv;
                lv.type = resolve(*s.type);
                lv.offset = frame_;
                frame_ += ty(lv.type).size;
                if (frame_ > frame_max_) frame_max_ = frame_;
                if (s.a) {
                    const int t = expr(*s.a);
                    convert(t, lv.type);
                    emit(Op::StoreL, lv.offset, 0, s.line);
                } else if (scalar(lv.type)) {
                    emit(Op::PushNull, 0, 0, s.line);
                    emit(Op::StoreL, lv.offset, 0, s.line);
                }
                scopes_.back()[s.name] = lv;
                return;
            }
            case StmtKind::Expr: {
                const int t = expr(*s.a);
                if (t != 0) emit(Op::Pop, 0, 0, s.line);
                return;
            }
            case StmtKind::Assign: assign(s); return;
            case StmtKind::If: {
                cond(*s.a);
                const int jz = emit(Op::Jz, 0, 0, s.line);
                stmt(*s.body);
                if (s.else_body) {
                    const int j = emit(Op::Jmp, 0, 0, s.line);
                    patch(jz, here());
                    stmt(*s.else_body);
                    patch(j, here());
                } else {
                    patch(jz, here());
                }
                return;
            }
            case StmtKind::While: {
                const int top = here();
                cond(*s.a);
                const int jz = emit(Op::Jz, 0, 0, s.line);
                loops_.push_back({});
                loops_.back().cont_target = top;
                stmt(*s.body);
                emit(Op::Jmp, top, 0, s.line);
                close_loop(here(), top);
                patch(jz, here());
                return;
            }
            case StmtKind::DoWhile: {
                const int top = here();
                loops_.push_back({});
                loops_.back().cont_target = -1;
                stmt(*s.body);
                const int ct = here();
                cond(*s.a);
                const int jz = emit(Op::Jz, 0, 0, s.line);
                emit(Op::Jmp, top, 0, s.line);
                patch(jz, here());
                close_loop(here(), ct);
                return;
            }
            case StmtKind::For: {
                scopes_.emplace_back();
                if (s.init) stmt(*s.init);
                const int top = here();
                int jz = -1;
                if (s.a) {
                    cond(*s.a);
                    jz = emit(Op::Jz, 0, 0, s.line);
                }
                loops_.push_back({});
                loops_.back().cont_target = -1;
                stmt(*s.body);
                const int ct = here();
                if (s.step) stmt(*s.step);
                emit(Op::Jmp, top, 0, s.line);
                if (jz >= 0) patch(jz, here());
                close_loop(here(), ct);
                scopes_.pop_back();
                return;
            }
            case StmtKind::Break:
            case StmtKind::Continue: {
                if (loops_.empty()) throw CompileError("break or continue outside a loop", s.line);
                const int j = emit(Op::Jmp, 0, 0, s.line);
                if (s.kind == StmtKind::Break) loops_.back().breaks.push_back(j);
                else loops_.back().continues.push_back(j);
                return;
            }
            case StmtKind::Return: {
                if (s.a) {
                    const int t = expr(*s.a);
                    convert(t, ret_type_);
                    emit(Op::RetV, 0, 0, s.line);
                } else {
                    emit(Op::Ret, 0, 0, s.line);
                }
                return;
            }
        }
    }

    struct Loop {
        int cont_target = -1;
        std::vector<int> breaks;
        std::vector<int> continues;
    };

    void close_loop(int break_target, int cont_target) {
        Loop l = std::move(loops_.back());
        loops_.pop_back();
        for (int b : l.breaks) patch(b, break_target);
        for (int c : l.continues) patch(c, l.cont_target >= 0 ? l.cont_target : cont_target);
    }

    void cond(const Expr& e) { expr(e); }

    Op arith_op(const std::string& o, bool fx, int line) {
        if (o == "+" || o == "+=") return fx ? Op::AddF : Op::AddI;
        if (o == "-" || o == "-=") return fx ? Op::SubF : Op::SubI;
        if (o == "*" || o == "*=") return fx ? Op::MulF : Op::MulI;
        if (o == "/" || o == "/=") return fx ? Op::DivF : Op::DivI;
        if (o == "%" || o == "%=") return fx ? Op::ModF : Op::ModI;
        if (o == "&" || o == "&=") return Op::BAnd;
        if (o == "|" || o == "|=") return Op::BOr;
        if (o == "^" || o == "^=") return Op::BXor;
        if (o == "<<" || o == "<<=") return Op::Shl;
        if (o == ">>" || o == ">>=") return Op::Shr;
        throw CompileError("unknown operator " + o, line);
    }

    bool direct_scalar(const Expr& e, bool& local, int& off, int& type) {
        if (e.kind != ExprKind::Name) return false;
        if (const LocalVar* lv = find_local(e.text)) {
            if (!scalar(lv->type)) return false;
            local = true;
            off = lv->offset;
            type = lv->type;
            return true;
        }
        const int g = lookup_global(e.text);
        if (g < 0) return false;
        const GlobalInfo& gi = p_.globals[std::size_t(g)];
        if (!scalar(gi.type)) return false;
        local = false;
        off = gi.offset;
        type = gi.type;
        return true;
    }

    void assign(const Stmt& s) {
        bool local = false;
        int off = 0, t = 0;
        const bool is_str_cat = s.op == "+=";
        if (direct_scalar(*s.a, local, off, t)) {
            if (s.op == "=") {
                const int rt = expr(*s.b);
                convert(rt, t);
            } else {
                emit(local ? Op::LoadL : Op::LoadG, off, 0, s.line);
                const int rt = expr(*s.b);
                apply_compound(s.op, t, rt, is_str_cat, s.line);
            }
            emit(local ? Op::StoreL : Op::StoreG, off, 0, s.line);
            return;
        }
        t = addr(*s.a);
        if (!scalar(t)) throw CompileError("assignment to an aggregate", s.line);
        if (s.op == "=") {
            const int rt = expr(*s.b);
            convert(rt, t);
        } else {
            emit(Op::Dup, 0, 0, s.line);
            emit(Op::LoadInd, 0, 0, s.line);
            const int rt = expr(*s.b);
            apply_compound(s.op, t, rt, is_str_cat, s.line);
        }
        emit(Op::StoreInd, 0, 0, s.line);
    }

    void apply_compound(const std::string& op, int lt, int rt, bool str_cat, int line) {
        const TypeKind lk = ty(lt).kind;
        if (str_cat && (lk == TypeKind::String || lk == TypeKind::Text)) {
            emit(Op::Concat, 0, 0, line);
            return;
        }
        const bool fx = lk == TypeKind::Fixed;
        if (fx && rt == 1) emit(Op::I2F, 0, 0, line);
        emit(arith_op(op, fx, line), 0, 0, line);
    }

    int addr(const Expr& e) {
        switch (e.kind) {
            case ExprKind::Name: {
                if (const LocalVar* lv = find_local(e.text)) {
                    const TypeKind k = ty(lv->type).kind;
                    if (k == TypeKind::ArrayRef || k == TypeKind::StructRef) {
                        emit(Op::LoadL, lv->offset, 0, e.line);
                        return ty(lv->type).elem;
                    }
                    emit(Op::AddrL, lv->offset, 0, e.line);
                    return lv->type;
                }
                const int g = lookup_global(e.text);
                if (g < 0) throw CompileError("unknown variable " + e.text, e.line);
                const GlobalInfo& gi = p_.globals[std::size_t(g)];
                const TypeKind k = ty(gi.type).kind;
                if (k == TypeKind::ArrayRef || k == TypeKind::StructRef) {
                    emit(Op::LoadG, gi.offset, 0, e.line);
                    return ty(gi.type).elem;
                }
                emit(Op::AddrG, gi.offset, 0, e.line);
                return gi.type;
            }
            case ExprKind::Index: {
                const int bt = addr(*e.kids[0]);
                const TypeInfo& b = ty(bt);
                if (b.kind != TypeKind::Array) throw CompileError("index on a non-array", e.line);
                const int it = expr(*e.kids[1]);
                (void)it;
                emit(Op::Index, b.count, ty(b.elem).size, e.line);
                return b.elem;
            }
            case ExprKind::Member: {
                const int bt = addr(*e.kids[0]);
                const TypeInfo& b = ty(bt);
                if (b.kind != TypeKind::Struct) throw CompileError("member of a non-struct", e.line);
                const StructInfo& si = p_.structs[std::size_t(b.struct_id)];
                for (const FieldInfo& f : si.fields)
                    if (f.name == e.text) {
                        if (f.offset) emit(Op::Offset, f.offset, 0, e.line);
                        return f.type;
                    }
                throw CompileError("unknown field " + e.text, e.line);
            }
            default: throw CompileError("not an lvalue", e.line);
        }
    }

    int expr(const Expr& e) {
        switch (e.kind) {
            case ExprKind::Int: emit(Op::PushI, std::int32_t(parse_int(e.text)), 0, e.line); return 1;
            case ExprKind::Fixed: emit(Op::PushI, std::int32_t(parse_fixed(e.text)), 0, e.line); return 2;
            case ExprKind::Char:
                emit(Op::PushI, e.text.empty() ? 0 : std::int32_t((unsigned char)e.text[0]), 0, e.line);
                return 1;
            case ExprKind::Bool: emit(Op::PushI, e.text == "true" ? 1 : 0, 0, e.line); return 3;
            case ExprKind::Null: emit(Op::PushNull, 0, 0, e.line); return kTypeNull;
            case ExprKind::String: {
                auto it = string_ids_.find(e.text);
                int id;
                if (it == string_ids_.end()) {
                    id = int(p_.strings.size());
                    p_.strings.push_back(e.text);
                    string_ids_[e.text] = id;
                } else {
                    id = it->second;
                }
                emit(Op::PushS, id, 0, e.line);
                return 4;
            }
            case ExprKind::Name: {
                bool local = false;
                int off = 0, t = 0;
                if (direct_scalar(e, local, off, t)) {
                    emit(local ? Op::LoadL : Op::LoadG, off, 0, e.line);
                    return t;
                }
                if (find_local(e.text) || lookup_global(e.text) >= 0) return addr(e);
                const int f = lookup_function(e.text);
                if (f >= 0) {
                    emit(Op::PushI, f, 0, e.line);
                    return 6;
                }
                throw CompileError("unknown name " + e.text, e.line);
            }
            case ExprKind::Index:
            case ExprKind::Member: {
                const int t = addr(e);
                if (scalar(t)) emit(Op::LoadInd, 0, 0, e.line);
                return t;
            }
            case ExprKind::Unary: {
                const int t = expr(*e.kids[0]);
                if (e.op == "-") emit(Op::NegI, 0, 0, e.line);
                else if (e.op == "!") emit(Op::LNot, 0, 0, e.line);
                else emit(Op::BitNot, 0, 0, e.line);
                return e.op == "!" ? 3 : t;
            }
            case ExprKind::Binary: return binary(e);
            case ExprKind::Call: return call(e);
        }
        throw CompileError("bad expression", e.line);
    }

    int binary(const Expr& e) {
        const std::string& o = e.op;
        if (o == "&&" || o == "||") {
            expr(*e.kids[0]);
            const int j = emit(o == "&&" ? Op::JzKeep : Op::JnzKeep, 0, 0, e.line);
            emit(Op::Pop, 0, 0, e.line);
            expr(*e.kids[1]);
            patch(j, here());
            return 3;
        }
        const int lt = type_of(*e.kids[0]);
        const int rt = type_of(*e.kids[1]);
        const TypeKind lk = ty(lt).kind, rk = ty(rt).kind;
        const bool strs = lk == TypeKind::String || lk == TypeKind::Text || rk == TypeKind::String || rk == TypeKind::Text;
        const bool fx = lk == TypeKind::Fixed || rk == TypeKind::Fixed;
        expr(*e.kids[0]);
        if (fx && lt == 1) emit(Op::I2F, 0, 0, e.line);
        expr(*e.kids[1]);
        if (fx && rt == 1) emit(Op::I2F, 0, 0, e.line);
        if (o == "==" || o == "!=") {
            if (strs) emit(o == "==" ? Op::EqS : Op::NeS, 0, 0, e.line);
            else emit(o == "==" ? Op::EqI : Op::NeI, 0, 0, e.line);
            return 3;
        }
        if (o == "<") { emit(Op::LtI, 0, 0, e.line); return 3; }
        if (o == "<=") { emit(Op::LeI, 0, 0, e.line); return 3; }
        if (o == ">") { emit(Op::GtI, 0, 0, e.line); return 3; }
        if (o == ">=") { emit(Op::GeI, 0, 0, e.line); return 3; }
        if (o == "+" && strs) {
            emit(Op::Concat, 0, 0, e.line);
            return (lk == TypeKind::Text || rk == TypeKind::Text) ? 5 : 4;
        }
        emit(arith_op(o, fx, e.line), 0, 0, e.line);
        if (fx) return 2;
        return lt;
    }

    void args(const Expr& e, const std::vector<int>& params, const std::string& name) {
        if (e.kids.size() != params.size())
            throw CompileError("wrong argument count for " + name + " (" + std::to_string(e.kids.size()) +
                                   " for " + std::to_string(params.size()) + ")",
                               e.line);
        for (std::size_t i = 0; i < params.size(); ++i) {
            const TypeKind pk = ty(params[i]).kind;
            if (pk == TypeKind::ArrayRef || pk == TypeKind::StructRef) {
                addr(*e.kids[i]);
                continue;
            }
            const int t = expr(*e.kids[i]);
            convert(t, params[i]);
        }
    }

    int call(const Expr& e) {
        const LocalVar* lv = find_local(e.text);
        const int g = lv ? -1 : lookup_global(e.text);
        if ((lv && ty(lv->type).kind == TypeKind::FuncRef) ||
            (g >= 0 && ty(p_.globals[std::size_t(g)].type).kind == TypeKind::FuncRef)) {
            for (const ExprP& a : e.kids) expr(*a);
            if (lv) emit(Op::LoadL, lv->offset, 0, e.line);
            else emit(Op::LoadG, p_.globals[std::size_t(g)].offset, 0, e.line);
            emit(Op::CallInd, int(e.kids.size()), 0, e.line);
            return 1;
        }
        const int f = lookup_function(e.text);
        if (f >= 0) {
            const std::vector<int> params = p_.functions[std::size_t(f)].params;
            args(e, params, e.text);
            emit(Op::Call, f, int(params.size()), e.line);
            return p_.functions[std::size_t(f)].ret;
        }
        auto it = p_.native_index.find(e.text);
        if (it != p_.native_index.end()) {
            const std::vector<int> params = p_.natives[std::size_t(it->second)].params;
            args(e, params, e.text);
            emit(Op::CallNative, it->second, int(params.size()), e.line);
            if (referenced_.insert(it->second).second) p_.natives_referenced = referenced_.size();
            return p_.natives[std::size_t(it->second)].ret;
        }
        NativeInfo n;
        n.name = e.text;
        n.ret = intern(TypeKind::Handle, "undeclared");
        for (const ExprP& a : e.kids) n.params.push_back(type_of(*a));
        if (const ImplicitProto* known = implicit_proto(e.text)) {
            n.ret = base_type(known->ret, e.line);
            if (known->params.size() == e.kids.size())
                for (std::size_t k = 0; k < known->params.size(); ++k) n.params[k] = base_type(known->params[k], e.line);
        }
        const int idx = int(p_.natives.size());
        p_.native_index[e.text] = idx;
        p_.natives.push_back(n);
        p_.undeclared_natives.push_back(e.text);
        for (const ExprP& a : e.kids) expr(*a);
        emit(Op::CallNative, idx, int(e.kids.size()), e.line);
        if (referenced_.insert(idx).second) p_.natives_referenced = referenced_.size();
        return n.ret;
    }

    Program& p_;
    std::string file_;
    std::unordered_map<std::string, int> struct_ids_;
    std::unordered_map<std::string, int> typedefs_;
    std::unordered_map<std::string, std::int64_t> const_ints_;
    std::unordered_map<std::string, int> string_ids_;
    std::set<int> referenced_;
    std::unordered_map<const Expr*, int> type_memo_;
    int cur_ = -1;
    std::vector<Ins>* code_ = nullptr;
    std::vector<int>* lines_ = nullptr;
    std::vector<std::unordered_map<std::string, LocalVar>> scopes_;
    std::vector<Loop> loops_;
    int frame_ = 0;
    int frame_max_ = 0;
    int ret_type_ = 0;
};

}

CompileResult compile(const std::vector<const SourceFile*>& files) {
    CompileResult r;
    r.program = std::make_shared<Program>();
    Compiler c(*r.program);
    c.run(files, r.errors);
    return r;
}

std::vector<const SourceFile*> ScriptBundle::ordered() const {
    std::vector<const SourceFile*> out;
    for (const auto& f : files) out.push_back(f.get());
    return out;
}

ScriptBundle load_bundle(const std::string& entry_path, const SourceReader& reader) {
    ScriptBundle b;
    std::set<std::string> seen;
    std::function<void(const std::string&)> visit = [&](const std::string& inc) {
        std::string key = inc;
        for (char& c : key)
            if (c == '\\') c = '/';
        std::string lowered = key;
        for (char& c : lowered) c = char(std::tolower((unsigned char)c));
        if (lowered.size() < 7 || lowered.compare(lowered.size() - 7, 7, ".galaxy") != 0) {
            key += ".galaxy";
            lowered += ".galaxy";
        }
        if (!seen.insert(lowered).second) return;
        std::string resolved, text;
        if (!reader(key, resolved, text)) {
            b.errors.push_back("include not found: " + key);
            return;
        }
        auto sf = std::make_unique<SourceFile>(parse_source(resolved, text));
        b.bytes += text.size();
        for (char c : text)
            if (c == '\n') ++b.lines;
        if (!sf->ok()) b.errors.push_back(resolved + ":" + std::to_string(sf->error_line) + ": " + sf->error);
        std::vector<std::string> incs;
        for (const Decl& d : sf->decls)
            if (d.kind == DeclKind::Include) incs.push_back(d.path);
        for (const std::string& i : incs) visit(i);
        b.files.push_back(std::move(sf));
    };
    visit(entry_path);
    return b;
}

}

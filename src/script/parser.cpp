#include <stdexcept>
#include <utility>

#include "omc/script/ast.hpp"
#include "omc/script/lexer.hpp"

namespace omc::script {

namespace {

struct ParseError : std::runtime_error {
    int line;
    ParseError(const std::string& m, int l) : std::runtime_error(m), line(l) {}
};

bool is_assign_op(const std::string& s) {
    return s == "=" || s == "+=" || s == "-=" || s == "*=" || s == "/=" || s == "%=" || s == "&=" ||
           s == "|=" || s == "^=" || s == "<<=" || s == ">>=";
}

int binary_prec(const std::string& s) {
    if (s == "||") return 1;
    if (s == "&&") return 2;
    if (s == "|") return 3;
    if (s == "^") return 4;
    if (s == "&") return 5;
    if (s == "==" || s == "!=") return 6;
    if (s == "<" || s == "<=" || s == ">" || s == ">=") return 7;
    if (s == "<<" || s == ">>") return 8;
    if (s == "+" || s == "-") return 9;
    if (s == "*" || s == "/" || s == "%") return 10;
    return 0;
}

class Parser {
  public:
    explicit Parser(std::vector<Token> toks) : t_(std::move(toks)) {}

    void file(SourceFile& out) {
        while (!at_end()) {
            if (is_punct(";")) {
                next();
                continue;
            }
            out.decls.push_back(decl());
        }
    }

  private:
    const Token& peek(std::size_t k = 0) const {
        std::size_t i = p_ + k;
        return i < t_.size() ? t_[i] : t_.back();
    }
    bool at_end() const { return peek().kind == TokKind::End; }
    bool is_punct(const char* s, std::size_t k = 0) const {
        return peek(k).kind == TokKind::Punct && peek(k).text == s;
    }
    bool is_word(const char* s, std::size_t k = 0) const {
        return peek(k).kind == TokKind::Ident && peek(k).text == s;
    }
    [[noreturn]] void error(const std::string& msg) const {
        throw ParseError(msg + " near '" + peek().text + "'", peek().line);
    }
    const Token& next() {
        const Token& t = peek();
        if (p_ < t_.size() - 1) ++p_;
        return t;
    }
    void expect(const char* s) {
        if (!is_punct(s)) error(std::string("expected '") + s + "'");
        next();
    }
    std::string ident() {
        if (peek().kind != TokKind::Ident) error("expected identifier");
        return next().text;
    }

    static bool is_template_type(const std::string& s) {
        return s == "funcref" || s == "arrayref" || s == "structref";
    }

    std::size_t skip_dims(std::size_t k) const {
        while (is_punct("[", k)) {
            int depth = 0;
            for (;;) {
                const Token& t = peek(k);
                if (t.kind == TokKind::End) return k;
                if (t.kind == TokKind::Punct && t.text == "[") ++depth;
                if (t.kind == TokKind::Punct && t.text == "]") {
                    --depth;
                    if (depth == 0) {
                        ++k;
                        break;
                    }
                }
                ++k;
            }
        }
        return k;
    }

    bool starts_local_decl() const {
        if (is_word("const")) return true;
        if (peek().kind != TokKind::Ident) return false;
        if (is_template_type(peek().text) && is_punct("<", 1)) return true;
        if (peek(1).kind == TokKind::Ident) return true;
        if (is_punct("[", 1)) {
            std::size_t k = skip_dims(1);
            return peek(k).kind == TokKind::Ident;
        }
        return false;
    }

    TypeRef type_ref() {
        TypeRef tr;
        tr.line = peek().line;
        tr.name = ident();
        if (is_template_type(tr.name) && is_punct("<")) {
            next();
            while (!is_punct(">")) {
                if (at_end()) error("unterminated template type");
                tr.template_args.push_back(next().text);
                if (is_punct(",")) next();
            }
            next();
        }
        while (is_punct("[")) {
            next();
            tr.dims.push_back(expr());
            expect("]");
        }
        return tr;
    }

    Decl decl() {
        Decl d;
        d.line = peek().line;
        if (is_word("include")) {
            next();
            if (peek().kind != TokKind::String) error("expected include path");
            d.kind = DeclKind::Include;
            d.path = next().text;
            if (is_punct(";")) next();
            return d;
        }
        if (is_word("struct")) {
            next();
            d.kind = DeclKind::Struct;
            d.name = ident();
            expect("{");
            while (!is_punct("}")) {
                if (at_end()) error("unterminated struct");
                Param f;
                f.type = type_ref();
                f.name = ident();
                while (is_punct("[")) {
                    next();
                    f.type.dims.push_back(expr());
                    expect("]");
                }
                expect(";");
                d.fields.push_back(std::move(f));
            }
            next();
            expect(";");
            return d;
        }
        if (is_word("typedef")) {
            next();
            d.kind = DeclKind::Typedef;
            d.type = type_ref();
            d.name = ident();
            expect(";");
            return d;
        }
        bool is_native = false;
        for (;;) {
            if (is_word("static")) {
                d.is_static = true;
                next();
            } else if (is_word("const")) {
                d.is_const = true;
                next();
            } else if (is_word("native")) {
                is_native = true;
                next();
            } else {
                break;
            }
        }
        d.type = type_ref();
        d.name = ident();
        if (is_punct("(")) {
            next();
            d.kind = is_native ? DeclKind::Native : DeclKind::Function;
            if (!is_punct(")")) {
                for (;;) {
                    Param pr;
                    pr.type = type_ref();
                    pr.name = ident();
                    d.params.push_back(std::move(pr));
                    if (is_punct(",")) {
                        next();
                        continue;
                    }
                    break;
                }
            }
            expect(")");
            if (is_punct(";")) {
                next();
                return d;
            }
            if (is_native) error("native with a body");
            d.body = block();
            return d;
        }
        d.kind = DeclKind::Var;
        while (is_punct("[")) {
            next();
            d.type.dims.push_back(expr());
            expect("]");
        }
        if (is_punct("=")) {
            next();
            d.init = expr();
        }
        expect(";");
        return d;
    }

    StmtP block() {
        auto s = std::make_unique<Stmt>();
        s->kind = StmtKind::Block;
        s->line = peek().line;
        expect("{");
        while (!is_punct("}")) {
            if (at_end()) error("unterminated block");
            s->kids.push_back(stmt());
        }
        next();
        return s;
    }

    StmtP simple_stmt() {
        auto s = std::make_unique<Stmt>();
        s->line = peek().line;
        ExprP lhs = expr();
        if (peek().kind == TokKind::Punct && is_assign_op(peek().text)) {
            s->kind = StmtKind::Assign;
            s->op = next().text;
            s->a = std::move(lhs);
            s->b = expr();
            return s;
        }
        s->kind = StmtKind::Expr;
        s->a = std::move(lhs);
        return s;
    }

    StmtP stmt() {
        const int line = peek().line;
        if (is_punct("{")) return block();
        if (is_punct(";")) {
            next();
            auto s = std::make_unique<Stmt>();
            s->line = line;
            return s;
        }
        if (is_word("if")) {
            next();
            auto s = std::make_unique<Stmt>();
            s->kind = StmtKind::If;
            s->line = line;
            expect("(");
            s->a = expr();
            expect(")");
            s->body = stmt();
            if (is_word("else")) {
                next();
                s->else_body = stmt();
            }
            return s;
        }
        if (is_word("while")) {
            next();
            auto s = std::make_unique<Stmt>();
            s->kind = StmtKind::While;
            s->line = line;
            expect("(");
            s->a = expr();
            expect(")");
            s->body = stmt();
            return s;
        }
        if (is_word("do")) {
            next();
            auto s = std::make_unique<Stmt>();
            s->kind = StmtKind::DoWhile;
            s->line = line;
            s->body = stmt();
            if (!is_word("while")) error("expected while");
            next();
            expect("(");
            s->a = expr();
            expect(")");
            expect(";");
            return s;
        }
        if (is_word("for")) {
            next();
            auto s = std::make_unique<Stmt>();
            s->kind = StmtKind::For;
            s->line = line;
            expect("(");
            if (!is_punct(";")) s->init = simple_stmt();
            expect(";");
            if (!is_punct(";")) s->a = expr();
            expect(";");
            if (!is_punct(")")) s->step = simple_stmt();
            expect(")");
            s->body = stmt();
            return s;
        }
        if (is_word("breakpoint") && is_punct(";", 1)) {
            next();
            next();
            auto s = std::make_unique<Stmt>();
            s->line = line;
            return s;
        }
        if (is_word("break") || is_word("continue")) {
            auto s = std::make_unique<Stmt>();
            s->kind = peek().text == "break" ? StmtKind::Break : StmtKind::Continue;
            s->line = line;
            next();
            expect(";");
            return s;
        }
        if (is_word("return")) {
            next();
            auto s = std::make_unique<Stmt>();
            s->kind = StmtKind::Return;
            s->line = line;
            if (!is_punct(";")) s->a = expr();
            expect(";");
            return s;
        }
        if (starts_local_decl()) {
            auto s = std::make_unique<Stmt>();
            s->kind = StmtKind::Local;
            s->line = line;
            if (is_word("const")) {
                s->is_const = true;
                next();
            }
            s->type = std::make_unique<TypeRef>(type_ref());
            s->name = ident();
            while (is_punct("[")) {
                next();
                s->type->dims.push_back(expr());
                expect("]");
            }
            if (is_punct("=")) {
                next();
                s->a = expr();
            }
            expect(";");
            return s;
        }
        StmtP s = simple_stmt();
        expect(";");
        return s;
    }

    ExprP make(ExprKind k, int line) {
        auto e = std::make_unique<Expr>();
        e->kind = k;
        e->line = line;
        return e;
    }

    ExprP expr(int min_prec = 1) {
        ExprP lhs = unary();
        for (;;) {
            if (peek().kind != TokKind::Punct) break;
            const int prec = binary_prec(peek().text);
            if (prec == 0 || prec < min_prec) break;
            const Token& op = next();
            ExprP rhs = expr(prec + 1);
            ExprP b = make(ExprKind::Binary, op.line);
            b->op = op.text;
            b->kids.push_back(std::move(lhs));
            b->kids.push_back(std::move(rhs));
            lhs = std::move(b);
        }
        return lhs;
    }

    ExprP unary() {
        if (peek().kind == TokKind::Punct &&
            (peek().text == "-" || peek().text == "!" || peek().text == "~" || peek().text == "+")) {
            const Token& op = next();
            ExprP inner = unary();
            if (op.text == "+") return inner;
            ExprP u = make(ExprKind::Unary, op.line);
            u->op = op.text;
            u->kids.push_back(std::move(inner));
            return u;
        }
        return postfix(primary());
    }

    ExprP postfix(ExprP e) {
        for (;;) {
            if (is_punct("[")) {
                const int line = next().line;
                ExprP ix = make(ExprKind::Index, line);
                ix->kids.push_back(std::move(e));
                ix->kids.push_back(expr());
                expect("]");
                e = std::move(ix);
                continue;
            }
            if (is_punct(".") || is_punct("->")) {
                const int line = next().line;
                ExprP m = make(ExprKind::Member, line);
                m->text = ident();
                m->kids.push_back(std::move(e));
                e = std::move(m);
                continue;
            }
            break;
        }
        return e;
    }

    ExprP primary() {
        const Token& t = peek();
        switch (t.kind) {
            case TokKind::Int: {
                ExprP e = make(ExprKind::Int, t.line);
                e->text = next().text;
                return e;
            }
            case TokKind::Fixed: {
                ExprP e = make(ExprKind::Fixed, t.line);
                e->text = next().text;
                return e;
            }
            case TokKind::String: {
                ExprP e = make(ExprKind::String, t.line);
                e->text = next().text;
                return e;
            }
            case TokKind::Char: {
                ExprP e = make(ExprKind::Char, t.line);
                e->text = next().text;
                return e;
            }
            case TokKind::Ident: {
                if (t.text == "true" || t.text == "false") {
                    ExprP e = make(ExprKind::Bool, t.line);
                    e->text = next().text;
                    return e;
                }
                if (t.text == "null") {
                    next();
                    return make(ExprKind::Null, t.line);
                }
                const int line = t.line;
                std::string name = next().text;
                if (is_punct("(")) {
                    next();
                    ExprP c = make(ExprKind::Call, line);
                    c->text = std::move(name);
                    if (!is_punct(")")) {
                        for (;;) {
                            c->kids.push_back(expr());
                            if (is_punct(",")) {
                                next();
                                continue;
                            }
                            break;
                        }
                    }
                    expect(")");
                    return c;
                }
                ExprP e = make(ExprKind::Name, line);
                e->text = std::move(name);
                return e;
            }
            case TokKind::Punct:
                if (t.text == "(") {
                    next();
                    ExprP e = expr();
                    expect(")");
                    return e;
                }
                break;
            default:
                break;
        }
        error("expected expression");
    }

    std::vector<Token> t_;
    std::size_t p_ = 0;
};

}

SourceFile parse_source(const std::string& path, const std::string& text) {
    SourceFile out;
    out.path = path;
    LexResult lr = lex(text);
    if (!lr.ok()) {
        out.error = lr.error;
        out.error_line = lr.error_line;
        return out;
    }
    out.token_count = lr.tokens.size() - 1;
    try {
        Parser p(std::move(lr.tokens));
        p.file(out);
    } catch (const ParseError& e) {
        out.error = e.what();
        out.error_line = e.line;
        out.decls.clear();
    }
    return out;
}

}

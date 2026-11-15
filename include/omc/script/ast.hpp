#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace omc::script {

struct Expr;
using ExprP = std::unique_ptr<Expr>;

struct TypeRef {
    std::string name;
    std::vector<std::string> template_args;
    std::vector<ExprP> dims;
    int line = 0;
};

enum class ExprKind : std::uint8_t { Int, Fixed, String, Char, Bool, Null, Name, Call, Index, Member, Unary, Binary };

struct Expr {
    ExprKind kind = ExprKind::Int;
    int line = 0;
    std::string text;
    std::string op;
    std::vector<ExprP> kids;
};

struct Stmt;
using StmtP = std::unique_ptr<Stmt>;

enum class StmtKind : std::uint8_t { Block, Local, Expr, Assign, If, While, For, DoWhile, Break, Continue, Return, Empty };

struct Stmt {
    StmtKind kind = StmtKind::Empty;
    int line = 0;
    std::unique_ptr<TypeRef> type;
    bool is_const = false;
    std::string name;
    std::string op;
    ExprP a;
    ExprP b;
    StmtP init;
    StmtP step;
    StmtP body;
    StmtP else_body;
    std::vector<StmtP> kids;
};

struct Param {
    TypeRef type;
    std::string name;
};

enum class DeclKind : std::uint8_t { Include, Var, Native, Function, Struct, Typedef };

struct Decl {
    DeclKind kind = DeclKind::Var;
    int line = 0;
    bool is_static = false;
    bool is_const = false;
    std::string name;
    std::string path;
    TypeRef type;
    ExprP init;
    std::vector<Param> params;
    StmtP body;
    std::vector<Param> fields;
};

struct SourceFile {
    std::string path;
    std::vector<Decl> decls;
    std::string error;
    int error_line = 0;
    std::size_t token_count = 0;
    bool ok() const { return error.empty(); }
};

SourceFile parse_source(const std::string& path, const std::string& text);

}

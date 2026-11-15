#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "omc/script/ast.hpp"

namespace omc::script {

enum class TypeKind : std::uint8_t { Void, Int, Fixed, Bool, String, Text, Handle, Struct, Array, FuncRef, ArrayRef, StructRef };

struct TypeInfo {
    TypeKind kind = TypeKind::Void;
    std::string name;
    int elem = -1;
    int count = 0;
    int struct_id = -1;
    int size = 1;
};

struct FieldInfo {
    std::string name;
    int type = 0;
    int offset = 0;
};

struct StructInfo {
    std::string name;
    std::vector<FieldInfo> fields;
    int size = 0;
};

enum class Op : std::uint8_t {
    Nop,
    PushI,
    PushS,
    PushNull,
    Pop,
    Dup,
    LoadG,
    StoreG,
    LoadL,
    StoreL,
    AddrG,
    AddrL,
    Index,
    Offset,
    LoadInd,
    StoreInd,
    AddI,
    SubI,
    MulI,
    DivI,
    ModI,
    AddF,
    SubF,
    MulF,
    DivF,
    ModF,
    NegI,
    BitNot,
    LNot,
    Shl,
    Shr,
    BAnd,
    BOr,
    BXor,
    Concat,
    EqI,
    NeI,
    LtI,
    LeI,
    GtI,
    GeI,
    EqS,
    NeS,
    I2F,
    Jmp,
    Jz,
    JzKeep,
    JnzKeep,
    Call,
    CallNative,
    CallInd,
    Ret,
    RetV,
};

struct Ins {
    Op op = Op::Nop;
    std::int32_t a = 0;
    std::int32_t b = 0;
};

struct FunctionInfo {
    std::string name;
    std::string file;
    bool is_static = false;
    bool defined = false;
    int ret = 0;
    std::vector<int> params;
    int frame_size = 0;
    std::vector<Ins> code;
    std::vector<int> lines;
};

struct NativeInfo {
    std::string name;
    int ret = 0;
    std::vector<int> params;
};

struct GlobalInfo {
    std::string name;
    std::string file;
    int type = 0;
    int offset = 0;
    bool is_const = false;
    bool is_static = false;
};

struct Program {
    std::vector<TypeInfo> types;
    std::vector<StructInfo> structs;
    std::vector<FunctionInfo> functions;
    std::vector<NativeInfo> natives;
    std::vector<GlobalInfo> globals;
    std::vector<std::string> strings;
    std::unordered_map<std::string, int> function_index;
    std::unordered_map<std::string, int> native_index;
    std::unordered_map<std::string, int> global_index;
    int global_slots = 0;
    int init_function = -1;
    std::size_t natives_referenced = 0;
    std::vector<std::string> undeclared_natives;

    int find_function(const std::string& name) const {
        auto it = function_index.find(name);
        return it == function_index.end() ? -1 : it->second;
    }
    int find_global(const std::string& name) const {
        auto it = global_index.find(name);
        return it == global_index.end() ? -1 : it->second;
    }
    const TypeInfo& type(int id) const { return types[std::size_t(id)]; }
};

struct CompileResult {
    std::shared_ptr<Program> program;
    std::vector<std::string> errors;
    bool ok() const { return errors.empty() && program; }
};

CompileResult compile(const std::vector<const SourceFile*>& files);

using SourceReader = std::function<bool(const std::string& include_path, std::string& resolved_path, std::string& text)>;

struct ScriptBundle {
    std::vector<std::unique_ptr<SourceFile>> files;
    std::vector<std::string> errors;
    std::size_t bytes = 0;
    std::size_t lines = 0;
    std::vector<const SourceFile*> ordered() const;
};

ScriptBundle load_bundle(const std::string& entry_path, const SourceReader& reader);

}

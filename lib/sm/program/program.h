#pragma once
#include <cstddef>
#include <iostream>
#include <string>
#include <vector>
#include "ast/common/pattern.h"
#include "common/errors.h"

namespace NTomatoInterpretato {
namespace NSm {

enum class EOpcode {
    Const,
    Ld,
    St,
    Read,
    Write,
    Binop,
    Label,
    Jmp,
    Jz,
    Jnz,
    Array,
    Sexp,
    String,
    Length,
    Elem,
    Set,
    ElemKeep,
    Field,
    Patt,
    Dup,
    Drop,
    Scope,
    Enter,
    Leave,
    Declare,
    Function,
    Call,
    CallStmt,
    Return,
    Match,
    MatchFail
};

struct Instruction {
    EOpcode opcode = EOpcode::Const;

    Integer value = 0;
    std::string name;
    std::string op;
    std::string text;

    Pos position;
    std::vector<std::string> parameters;
    std::optional<Pattern> pattern;
};

std::string to_string(const Instruction& instruction);

class Program {
public:

    void emit(Instruction&& instruction) {
        instructions_.push_back(std::move(instruction));
    }

    void emit_const(Integer value, Pos position = Pos()) {
        emit(Instruction{.opcode = EOpcode::Const, .value = value, .position = position});
    }

    void emit_load(const std::string& name, Pos position = Pos()) {
        emit(Instruction{.opcode = EOpcode::Ld, .name = name, .position = position});
    }

    void emit_store(const std::string& name, Pos position = Pos()) {
        emit(Instruction{.opcode = EOpcode::St, .name = name, .position = position});
    }

    void emit_read(Pos position = Pos()) {
        emit(Instruction{.opcode = EOpcode::Read, .position = position});
    }

    void emit_write(Pos position = Pos()) {
        emit(Instruction{.opcode = EOpcode::Write, .position = position});
    }

    void emit_binop(const std::string& op, Pos position = Pos()) {
        emit(Instruction{.opcode = EOpcode::Binop, .op = op, .position = position});
    }

    void emit_label(const std::string& label) {
        emit(Instruction{.opcode = EOpcode::Label, .name = label});
    }

    void emit_jump(const std::string& label) {
        emit(Instruction{.opcode = EOpcode::Jmp, .name = label});
    }

    void emit_jump_if_zero(const std::string& label, Pos position = Pos()) {
        emit(Instruction{.opcode = EOpcode::Jz, .name = label, .position = position});
    }

    void emit_jump_if_not_zero(const std::string& label, Pos position = Pos()) {
        emit(Instruction{.opcode = EOpcode::Jnz, .name = label, .position = position});
    }

    void emit_array(Integer count, Pos position = Pos()) {
        emit(Instruction{.opcode = EOpcode::Array, .value = count, .position = position});
    }

    void emit_sexp(const std::string& tag, Integer count, Pos position = Pos()) {
        emit(Instruction{.opcode = EOpcode::Sexp, .value = count, .text = tag, .position = position});
    }

    void emit_string(const std::string& text, Pos position = Pos()) {
        emit(Instruction{.opcode = EOpcode::String, .text = text, .position = position});
    }

    void emit_length(Pos position = Pos()) {
        emit(Instruction{.opcode = EOpcode::Length, .position = position});
    }

    void emit_elem(Pos position = Pos()) {
        emit(Instruction{.opcode = EOpcode::Elem, .position = position});
    }

    void emit_set(Pos position = Pos()) {
        emit(Instruction{.opcode = EOpcode::Set, .position = position});
    }

    void emit_elem_keep(Pos position) {
        emit(Instruction{.opcode = EOpcode::ElemKeep, .position = position});
    }

    void emit_field() { emit(Instruction{.opcode = EOpcode::Field}); }
    void emit_dup() { emit(Instruction{.opcode = EOpcode::Dup}); }
    void emit_drop() { emit(Instruction{.opcode = EOpcode::Drop}); }

    void emit_pattern_type(const std::string& type) {
        emit(Instruction{.opcode = EOpcode::Patt, .op = "#" + type});
    }

    void emit_pattern_tag(const std::string& tag, Integer count) {
        emit(Instruction{.opcode = EOpcode::Patt, .value = count, .op = "Tag", .text = tag});
    }

    void emit_scope() { emit(Instruction{.opcode = EOpcode::Scope}); }
    void emit_enter() { emit(Instruction{.opcode = EOpcode::Enter}); }
    void emit_leave() { emit(Instruction{.opcode = EOpcode::Leave}); }

    void emit_declare(const std::string& name) {
        emit(Instruction{.opcode = EOpcode::Declare, .name = name});
    }

    void emit_function(const std::string& name, const std::string& entry, const std::vector<std::string>& parameters) {
        emit(Instruction{.opcode = EOpcode::Function, .name = name, .text = entry, .parameters = parameters});
    }

    void emit_call(const std::string& name, Integer count, bool result, Pos position) {
        emit(Instruction{.opcode = result ? EOpcode::Call : EOpcode::CallStmt,
            .value = count, .name = name, .position = position});
    }

    void emit_return() { emit(Instruction{.opcode = EOpcode::Return}); }

    void emit_match_fail(Pos position) {
        emit(Instruction{.opcode = EOpcode::MatchFail, .position = position});
    }

    std::string new_label() {
        return "L" + std::to_string(next_label_++);
    }

    const std::vector<Instruction>& instructions() const {
        return instructions_;
    }

    std::size_t size() const {
        return instructions_.size();
    }

    void print(std::ostream& output) const;
    static Program read(std::istream& input);

private:

    std::vector<Instruction> instructions_;
    std::size_t next_label_ = 1;

};

}
}

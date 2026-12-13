#include "sm/compiler/pattern.h"

namespace NTomatoInterpretato::NSm {

namespace {

using Kind = Pattern::Kind;

void compile_list(Program& program, const Pattern& pattern, const std::string& reject) {
    for (const auto& head : pattern.children) {
        program.emit_dup();
        program.emit_pattern_tag("cons", 2);
        program.emit_jump_if_zero(reject);
        program.emit_dup();
        program.emit_const(0);
        program.emit_field();
        CompilePattern(program, head, reject);
        program.emit_const(1);
        program.emit_field();
    }
    program.emit_dup();
    program.emit_pattern_tag("nil", 0);
    program.emit_jump_if_zero(reject);
}

void compile_value(Program& program, const Pattern& pattern, const std::string& reject) {
    program.emit_dup();
    switch (pattern.kind) {
        case Kind::Char: program.emit_pattern_type("int"); break;
        case Kind::String: program.emit_pattern_type("string"); break;
        case Kind::Type: program.emit_pattern_type(pattern.text); break;
        case Kind::Array: program.emit_pattern_type("array"); break;
        case Kind::Sexp:
            program.emit_pattern_tag(pattern.text, static_cast<Integer>(pattern.children.size()));
            break;
        case Kind::Cons: program.emit_pattern_tag("cons", 2); break;
        default: throw ast_error("Unknown pattern kind");
    }
    program.emit_jump_if_zero(reject);

    if (pattern.kind == Kind::Char || pattern.kind == Kind::String || pattern.kind == Kind::Array) {
        program.emit_dup();
        if (pattern.kind == Kind::Char) program.emit_const(pattern.character);
        if (pattern.kind == Kind::String) program.emit_string(pattern.text);
        if (pattern.kind == Kind::Array) {
            program.emit_length();
            program.emit_const(static_cast<Integer>(pattern.children.size()));
        }
        program.emit_binop("==");
        program.emit_jump_if_zero(reject);
    }
    for (std::size_t i = 0; i < pattern.children.size(); ++i) {
        program.emit_dup();
        program.emit_const(static_cast<Integer>(i));
        // ELEM indexes logical lists. Constructor patterns always inspect raw fields.
        if (pattern.kind == Kind::Array) program.emit_elem();
        else program.emit_field();
        CompilePattern(program, pattern.children[i], reject);
    }
}

}

void CompilePattern(Program& program, const Pattern& pattern, const std::string& failure) {
    if (pattern.kind == Kind::Any) {
        program.emit_drop();
        return;
    }
    if (pattern.kind == Kind::Bind && pattern.children.empty()) {
        program.emit_declare(pattern.text);
        return;
    }

    const auto reject = program.new_label();
    const auto done = program.new_label();
    if (pattern.kind == Kind::Bind) {
        program.emit_dup();
        CompilePattern(program, pattern.children.front(), reject);
        program.emit_declare(pattern.text);
    } else {
        if (pattern.kind == Kind::List) compile_list(program, pattern, reject);
        else compile_value(program, pattern, reject);
        program.emit_drop();
    }
    program.emit_jump(done);
    program.emit_label(reject);
    program.emit_drop();
    program.emit_jump(failure);
    program.emit_label(done);
}

}

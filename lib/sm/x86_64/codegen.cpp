#include "sm/x86_64/codegen.h"
#include <algorithm>
#include <limits>
#include <sstream>
#include <unordered_map>

namespace NTomatoInterpretato::NSm {

namespace {

constexpr std::size_t slot_size = sizeof(Integer);

struct FrameLayout {
    std::unordered_map<std::string, std::size_t> variables;
    std::vector<std::size_t> depth_before;
    std::size_t size = 0;

    std::size_t variable(const std::string& name, Pos position = {}) const {
        const auto found = variables.find(name);
        if (found == variables.end()) {
            throw interpret_error("Variable '" + name + "' is not defined", position);
        }
        return found->second;
    }
};

const char* mnemonic(const Instruction& instruction) {
    if (instruction.op == "+") return "add";
    if (instruction.op == "-") return "sub";
    if (instruction.op == "*") return "imul";
    throw interpret_error("x86-64 does not support " + to_string(instruction), instruction.position);
}

FrameLayout analyze_frame(const Program& program) {
    constexpr std::size_t alignment = 16;
    constexpr std::size_t max_frame = std::numeric_limits<std::int32_t>::max() / alignment * alignment;

    FrameLayout frame;
    frame.depth_before.reserve(program.size());
    std::size_t depth = 0;
    std::size_t max_depth = 0;
    // Labels and jumps require checking incoming stack heights at each join.
    // For straight-line code every instruction has a single predecessor.
    for (const auto& instruction : program.instructions()) {
        frame.depth_before.push_back(depth);
        switch (instruction.opcode) {
            case EOpcode::Const:
                ++depth;
                break;
            case EOpcode::Ld:
                frame.variable(instruction.name, instruction.position);
                ++depth;
                break;
            case EOpcode::St:
            case EOpcode::Declare: {
                if (depth == 0) {
                    throw interpret_error(to_string(instruction) + ": stack is empty", instruction.position);
                }
                const bool inserted = frame.variables.try_emplace(instruction.name, frame.variables.size()).second;
                if (instruction.opcode == EOpcode::Declare && !inserted) {
                    throw interpret_error("Variable '" + instruction.name + "' is already declared", instruction.position);
                }
                --depth;
                break;
            }
            case EOpcode::Binop:
                mnemonic(instruction);
                if (depth < 2) {
                    throw interpret_error(to_string(instruction) + ": expected two operands", instruction.position);
                }
                --depth;
                break;
            default:
                throw interpret_error("x86-64 does not support " + to_string(instruction), instruction.position);
        }
        max_depth = std::max(max_depth, depth);
    }

    if (frame.variables.size() + max_depth > max_frame / slot_size) {
        throw interpret_error("x86-64 stack frame is too large");
    }
    const auto used_bytes = (frame.variables.size() + max_depth) * slot_size;
    frame.size = (used_bytes + alignment - 1) / alignment * alignment;
    return frame;
}

std::string operand(std::size_t index) {
    return "QWORD PTR [rsp + " + std::to_string(index * slot_size) + "]";
}

std::string local(std::size_t index) {
    return "QWORD PTR [rbp - " + std::to_string((index + 1) * slot_size) + "]";
}

}

std::string GenerateX86_64(const Program& program, const std::string& result_name) {
    const auto frame = analyze_frame(program);
    std::ostringstream output;
    output << ".intel_syntax noprefix\n"
           << ".text\n"
           << ".globl tomato_main\n"
           << "tomato_main:\n"
           << "    push rbp\n"
           << "    mov rbp, rsp\n";
    if (frame.size != 0) output << "    sub rsp, " << frame.size << '\n';

    for (std::size_t i = 0; i < program.size(); ++i) {
        const auto& instruction = program.instructions()[i];
        const auto depth = frame.depth_before[i];
        switch (instruction.opcode) {
            case EOpcode::Const:
                output << "    mov rax, " << instruction.value << '\n'
                       << "    mov " << operand(depth) << ", rax\n";
                break;
            case EOpcode::Ld:
                output << "    mov rax, " << local(frame.variable(instruction.name)) << '\n'
                       << "    mov " << operand(depth) << ", rax\n";
                break;
            case EOpcode::St:
            case EOpcode::Declare:
                output << "    mov rax, " << operand(depth - 1) << '\n'
                       << "    mov " << local(frame.variable(instruction.name)) << ", rax\n";
                break;
            case EOpcode::Binop: {
                const auto left = operand(depth - 2);
                output << "    mov rax, " << left << '\n'
                       << "    " << mnemonic(instruction) << " rax, " << operand(depth - 1) << '\n'
                       << "    mov " << left << ", rax\n";
                break;
            }
            default:
                throw interpret_error("x86-64 does not support " + to_string(instruction), instruction.position);
        }
    }

    if (result_name.empty()) output << "    xor eax, eax\n";
    else output << "    mov rax, " << local(frame.variable(result_name)) << '\n';
    output << "    leave\n"
           << "    ret\n";
    return std::move(output).str();
}

}

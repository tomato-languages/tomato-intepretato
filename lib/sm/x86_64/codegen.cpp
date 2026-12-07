#include "sm/x86_64/codegen.h"
#include <algorithm>
#include <limits>
#include <sstream>
#include <unordered_map>

namespace NTomatoInterpretato::NSm {

std::string GenerateX86_64(const Program& program) {
    constexpr std::size_t slot_size = sizeof(Integer);
    constexpr std::size_t alignment = 16;
    constexpr std::size_t max_frame = std::numeric_limits<std::int32_t>::max() / alignment * alignment;

    std::unordered_map<std::string, std::size_t> variables;
    std::size_t depth = 0;
    std::size_t max_depth = 0;
    std::ostringstream body;

    const auto operand = [](std::size_t index) {
        return "QWORD PTR [rsp + " + std::to_string(index * slot_size) + "]";
    };
    const auto local = [](std::size_t index) {
        return "QWORD PTR [rbp - " + std::to_string((index + 1) * slot_size) + "]";
    };

    for (const auto& instruction : program.instructions()) {
        switch (instruction.opcode) {
            case EOpcode::Const:
                body << "    mov rax, " << instruction.value << '\n'
                     << "    mov " << operand(depth++) << ", rax\n";
                break;

            case EOpcode::Ld: {
                const auto found = variables.find(instruction.name);
                if (found == variables.end()) {
                    throw interpret_error("Variable '" + instruction.name + "' is not defined", instruction.position);
                }
                body << "    mov rax, " << local(found->second) << '\n'
                     << "    mov " << operand(depth++) << ", rax\n";
                break;
            }

            case EOpcode::St:
            case EOpcode::Declare: {
                if (depth == 0) {
                    throw interpret_error(to_string(instruction) + ": stack is empty", instruction.position);
                }
                const auto [variable, inserted] = variables.try_emplace(instruction.name, variables.size());
                if (instruction.opcode == EOpcode::Declare && !inserted) {
                    throw interpret_error("Variable '" + instruction.name + "' is already declared", instruction.position);
                }
                body << "    mov rax, " << operand(--depth) << '\n'
                     << "    mov " << local(variable->second) << ", rax\n";
                break;
            }

            case EOpcode::Binop: {
                const char* mnemonic;
                if (instruction.op == "+") mnemonic = "add";
                else if (instruction.op == "-") mnemonic = "sub";
                else if (instruction.op == "*") mnemonic = "imul";
                else {
                    throw interpret_error("x86-64 does not support " + to_string(instruction), instruction.position);
                }
                if (depth < 2) {
                    throw interpret_error(to_string(instruction) + ": expected two operands", instruction.position);
                }
                const auto right = operand(--depth);
                const auto left = operand(depth - 1);
                body << "    mov rax, " << left << '\n'
                     << "    " << mnemonic << " rax, " << right << '\n'
                     << "    mov " << left << ", rax\n";
                break;
            }

            default:
                throw interpret_error("x86-64 does not support " + to_string(instruction), instruction.position);
        }
        max_depth = std::max(max_depth, depth);
    }

    if (variables.size() + max_depth > max_frame / slot_size) {
        throw interpret_error("x86-64 stack frame is too large");
    }
    const auto used_bytes = (variables.size() + max_depth) * slot_size;
    const auto frame_size = (used_bytes + alignment - 1) / alignment * alignment;

    std::ostringstream output;
    output << ".intel_syntax noprefix\n"
           << ".text\n"
           << ".globl tomato_main\n"
           << "tomato_main:\n"
           << "    push rbp\n"
           << "    mov rbp, rsp\n";
    if (frame_size != 0) output << "    sub rsp, " << frame_size << '\n';
    output << body.view()
           << "    xor eax, eax\n"
           << "    leave\n"
           << "    ret\n";
    return std::move(output).str();
}

}

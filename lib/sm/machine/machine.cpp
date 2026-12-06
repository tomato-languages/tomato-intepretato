#include "sm/machine/machine.h"
#include <memory>

namespace NTomatoInterpretato {
namespace NSm {

Value StackMachine::pop(const Instruction& instruction) {
    if (stack_.size() == stack_floor_) {
        throw interpret_error(to_string(instruction) + ": stack is empty", instruction.position);
    }

    Value value = stack_.back();
    stack_.pop_back();

    return value;
}

std::unordered_map<std::string, std::size_t> StackMachine::collect_labels(const Program& program) const {
    std::unordered_map<std::string, std::size_t> labels;

    const auto& instructions = program.instructions();
    for (std::size_t i = 0; i < instructions.size(); ++i) {
        if (instructions[i].opcode != EOpcode::Label) {
            continue;
        }

        if (labels.contains(instructions[i].name)) {
            throw interpret_error("Duplicate label '" + instructions[i].name + "'");
        }

        labels[instructions[i].name] = i;
    }

    return labels;
}

bool StackMachine::run(const Program& program) {
    stack_.clear();
    stack_floor_ = 0;
    LexicalEnvironment<const Instruction*> environment;
    struct CallFrame {
        std::size_t next_ip;
        std::size_t scope_size;
        std::size_t previous_floor;
        bool result_needed;
    };
    std::vector<CallFrame> calls;
    const auto labels = collect_labels(program);
    const auto& instructions = program.instructions();
    for (const auto& instruction : instructions) {
        if ((instruction.opcode == EOpcode::Jmp || instruction.opcode == EOpcode::Jz ||
             instruction.opcode == EOpcode::Jnz) && !labels.contains(instruction.name)) {
            throw interpret_error("Unknown label '" + instruction.name + "'", instruction.position);
        }
        if (instruction.opcode == EOpcode::Function && !labels.contains(instruction.text)) {
            throw interpret_error("Unknown label '" + instruction.text + "'", instruction.position);
        }
    }

    auto jump_to = [&](const Instruction& instruction) {
        auto it = labels.find(instruction.name);
        if (it == labels.end()) {
            throw interpret_error("Unknown label '" + instruction.name + "'", instruction.position);
        }
        return it->second;
    };

    std::size_t ip = 0;

    while (ip < instructions.size()) {
        const Instruction& instruction = instructions[ip];

        switch (instruction.opcode) {
            case EOpcode::Const:
                stack_.push_back(instruction.value);
                break;

            case EOpcode::Ld:
                stack_.push_back(environment.load(instruction.name, instruction.position));
                break;

            case EOpcode::St:
                environment.store(instruction.name, pop(instruction));
                break;

            case EOpcode::Read: {
                Value input;
                try {
                    input = ValueOps::ReadValue(input_);
                } catch (const interpret_error& error) {
                    throw interpret_error(std::string("READ: ") + error.what(), instruction.position);
                }
                stack_.push_back(std::move(input));
                break;
            }

            case EOpcode::Write:
                ValueOps::Write(output_, pop(instruction));
                break;

            case EOpcode::Binop: {
                Value rhs = pop(instruction);
                Value lhs = pop(instruction);
                stack_.push_back(ValueOps::Apply(instruction.op, lhs, rhs));
                break;
            }

            case EOpcode::Array: {
                const auto count = static_cast<std::size_t>(instruction.value);
                if (stack_.size() - stack_floor_ < count) {
                    throw interpret_error(to_string(instruction) + ": stack is empty", instruction.position);
                }
                auto array = std::make_shared<ArrayData>();
                array->elements.resize(count);
                for (std::size_t i = count; i > 0; --i) array->elements[i - 1] = pop(instruction);
                stack_.push_back(std::move(array));
                break;
            }

            case EOpcode::Sexp: {
                const auto count = static_cast<std::size_t>(instruction.value);
                if (stack_.size() - stack_floor_ < count) {
                    throw interpret_error(to_string(instruction) + ": stack is empty", instruction.position);
                }
                std::vector<Value> elements(count);
                for (std::size_t i = count; i > 0; --i) elements[i - 1] = pop(instruction);
                stack_.push_back(ValueOps::MakeSexp(instruction.text, std::move(elements)));
                break;
            }

            case EOpcode::String:
                stack_.push_back(std::make_shared<std::string>(instruction.text));
                break;

            case EOpcode::Length:
                stack_.push_back(ValueOps::Length(pop(instruction)));
                break;

            case EOpcode::Elem: {
                Value index = pop(instruction);
                Value container = pop(instruction);
                stack_.push_back(ValueOps::Elem(container, index));
                break;
            }

            case EOpcode::Set: {
                Value value = pop(instruction);
                Value index = pop(instruction);
                Value container = pop(instruction);
                ValueOps::SetElem(container, index, value);
                break;
            }

            case EOpcode::ElemKeep: {
                const auto size = stack_.size();
                if (size - stack_floor_ < 2) throw interpret_error("ELEM_KEEP: stack is empty", instruction.position);
                Value element = ValueOps::Elem(stack_[size - 2], stack_[size - 1]);
                stack_.push_back(std::move(element));
                break;
            }

            case EOpcode::Field: {
                const auto index = ValueOps::AsInteger(pop(instruction));
                const auto value = pop(instruction);
                const auto* sexp = std::get_if<SexpRef>(&value.data);
                if (!sexp || index < 0 || static_cast<std::size_t>(index) >= (*sexp)->elements.size()) {
                    throw interpret_error("Invalid S-expression field index", instruction.position);
                }
                stack_.push_back((*sexp)->elements[static_cast<std::size_t>(index)]);
                break;
            }

            case EOpcode::Patt: {
                const auto value = pop(instruction);
                bool matches;
                if (instruction.op == "#int") matches = std::holds_alternative<Integer>(value.data);
                else if (instruction.op == "#string") matches = std::holds_alternative<StringRef>(value.data);
                else if (instruction.op == "#array") matches = std::holds_alternative<ArrayRef>(value.data);
                else if (instruction.op == "#sexp") matches = std::holds_alternative<SexpRef>(value.data);
                else {
                    const auto* sexp = std::get_if<SexpRef>(&value.data);
                    matches = sexp && (*sexp)->tag == instruction.text &&
                        (*sexp)->elements.size() == static_cast<std::size_t>(instruction.value);
                }
                stack_.push_back(Integer{matches});
                break;
            }

            case EOpcode::Dup:
                if (stack_.size() == stack_floor_) {
                    throw interpret_error("DUP: stack is empty", instruction.position);
                }
                stack_.push_back(stack_.back());
                break;

            case EOpcode::Drop:
                pop(instruction);
                break;

            case EOpcode::Scope:
            case EOpcode::Enter:
                environment.enter(environment.current());
                break;

            case EOpcode::Leave: {
                const auto minimum = calls.empty() ? 1 : calls.back().scope_size + 1;
                if (environment.size() <= minimum) throw interpret_error("No scope to leave", instruction.position);
                environment.restore(environment.size() - 1);
                break;
            }

            case EOpcode::Declare:
                environment.declare(instruction.name, pop(instruction));
                break;

            case EOpcode::Function:
                environment.define(instruction.name, &instruction);
                break;

            case EOpcode::Call:
            case EOpcode::CallStmt: {
                const auto count = static_cast<std::size_t>(instruction.value);
                if (stack_.size() - stack_floor_ < count) {
                    throw interpret_error(to_string(instruction) + ": stack is empty", instruction.position);
                }
                auto declaration = environment.find_function(instruction.name);
                if (!declaration) {
                    std::vector<Value> arguments(count);
                    for (std::size_t i = count; i > 0; --i) arguments[i - 1] = pop(instruction);
                    auto value = ValueOps::LegacyConstructor(instruction.name, std::move(arguments), instruction.position);
                    if (instruction.opcode == EOpcode::Call) stack_.push_back(std::move(value));
                    break;
                }
                auto [function, parent] = *declaration;
                if (count != function->parameters.size()) {
                    throw interpret_error("Wrong number of arguments for '" + instruction.name + "'", instruction.position);
                }
                if (environment.size() >= static_cast<std::size_t>(kMaxNestingDepth)) {
                    throw interpret_error("Function calls are nested too deeply", instruction.position);
                }
                calls.push_back({ip + 1, environment.size(), stack_floor_, instruction.opcode == EOpcode::Call});
                environment.enter(parent);
                stack_floor_ = stack_.size() - count;
                for (std::size_t i = 0; i < count; ++i) {
                    environment.declare(function->parameters[i], std::move(stack_[stack_floor_ + i]));
                }
                stack_.resize(stack_floor_);
                ip = labels.at(function->text);
                continue;
            }

            case EOpcode::Return: {
                if (calls.empty()) throw interpret_error("Return outside a function", instruction.position);
                Value value = pop(instruction);
                stack_.resize(stack_floor_);
                auto frame = calls.back();
                calls.pop_back();
                environment.restore(frame.scope_size);
                stack_floor_ = frame.previous_floor;
                if (frame.result_needed) stack_.push_back(std::move(value));
                ip = frame.next_ip;
                continue;
            }

            case EOpcode::Match: {
                if (stack_.size() == stack_floor_) {
                    throw interpret_error("MATCH: stack is empty", instruction.position);
                }
                auto bindings = instruction.pattern->match(stack_.back());
                if (bindings) {
                    stack_.pop_back();
                    for (auto& [name, bound] : *bindings) environment.declare(name, std::move(bound));
                }
                stack_.push_back(Integer{bindings.has_value()});
                break;
            }

            case EOpcode::MatchFail:
                throw interpret_error("No switch case matched", instruction.position);

            case EOpcode::Label:
                break;

            case EOpcode::Jmp:
                ip = jump_to(instruction);
                continue;

            case EOpcode::Jz:
                if (!ValueOps::IsTrue(pop(instruction))) {
                    ip = jump_to(instruction);
                    continue;
                }
                break;

            case EOpcode::Jnz:
                if (ValueOps::IsTrue(pop(instruction))) {
                    ip = jump_to(instruction);
                    continue;
                }
                break;

            default:
                throw interpret_error("Unknown stack machine opcode", instruction.position);
        }

        ++ip;
    }

    if (!calls.empty()) throw interpret_error("Function ended without RETURN");
    output_.flush();

    return true;
}

}
}

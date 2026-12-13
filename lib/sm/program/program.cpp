#include "sm/program/program.h"
#include <cctype>
#include <sstream>
#include <nlohmann/json.hpp>

namespace NTomatoInterpretato {
namespace NSm {

namespace {

std::string quote(const std::string& text) {
    std::string result = "\"";
    for (char ch : text) {
        switch (ch) {
            case '\\': result += "\\\\"; break;
            case '"':  result += "\\\""; break;
            case '\n': result += "\\n"; break;
            case '\r': result += "\\r"; break;
            case '\t': result += "\\t"; break;
            default:   result += ch;
        }
    }
    return result + '"';
}

bool read_quoted(std::istream& source, std::string& text) {
    char ch;
    if (!(source >> ch) || ch != '"') return false;
    while (source.get(ch)) {
        if (ch == '"') return true;
        if (ch != '\\') {
            text += ch;
            continue;
        }
        if (!source.get(ch)) return false;
        switch (ch) {
            case '\\': text += '\\'; break;
            case '"':  text += '"'; break;
            case 'n':  text += '\n'; break;
            case 'r':  text += '\r'; break;
            case 't':  text += '\t'; break;
            default:   return false;
        }
    }
    return false;
}

std::string format_name(const std::string& name) {
    if (name.empty() || name.find_first_of(" \t\r\n\v\f\"\\") != std::string::npos) return quote(name);
    return name;
}

bool read_name(std::istream& source, std::string& name) {
    if ((source >> std::ws).peek() != '"') return static_cast<bool>(source >> name);
    if (!read_quoted(source, name)) return false;
    const auto next = source.peek();
    return next == std::char_traits<char>::eof() || std::isspace(next);
}

}

std::string to_string(const Instruction& instruction) {
    switch (instruction.opcode) {
        case EOpcode::Const:       return "CONST " + std::to_string(instruction.value);
        case EOpcode::Ld:          return "LD " + format_name(instruction.name);
        case EOpcode::St:          return "ST " + format_name(instruction.name);
        case EOpcode::Read:        return "READ";
        case EOpcode::Write:       return "WRITE";
        case EOpcode::Binop:       return "BINOP " + instruction.op;
        case EOpcode::Label:       return "LABEL " + instruction.name;
        case EOpcode::Jmp:         return "JMP " + instruction.name;
        case EOpcode::Jz:          return "JZ " + instruction.name;
        case EOpcode::Jnz:         return "JNZ " + instruction.name;
        case EOpcode::Array:       return "ARRAY " + std::to_string(instruction.value);
        case EOpcode::Sexp:        return "SEXP " + quote(instruction.text) + " " + std::to_string(instruction.value);
        case EOpcode::String:      return "STRING " + quote(instruction.text);
        case EOpcode::Length:      return "LENGTH";
        case EOpcode::Elem:        return "ELEM";
        case EOpcode::Set:         return "SET";
        case EOpcode::ElemKeep:    return "ELEM_KEEP";
        case EOpcode::Field:       return "FIELD";
        case EOpcode::Patt:
            if (instruction.op == "Tag") {
                return "PATT Tag " + quote(instruction.text) + " " + std::to_string(instruction.value);
            }
            return "PATT " + instruction.op;
        case EOpcode::Dup:         return "DUP";
        case EOpcode::Drop:        return "DROP";
        case EOpcode::Scope:       return "SCOPE";
        case EOpcode::Enter:       return "ENTER";
        case EOpcode::Leave:       return "LEAVE";
        case EOpcode::Declare:     return "DECLARE " + format_name(instruction.name);
        case EOpcode::Function:    return "FUN " + format_name(instruction.name) + " " + instruction.text + " " +
                                          nlohmann::json(instruction.parameters).dump();
        case EOpcode::Call:        return "CALL " + format_name(instruction.name) + " " + std::to_string(instruction.value);
        case EOpcode::CallStmt:    return "CALL_STMT " + format_name(instruction.name) + " " + std::to_string(instruction.value);
        case EOpcode::Return:      return "RETURN";
        case EOpcode::Match:       return "MATCH " + instruction.pattern->json().dump();
        case EOpcode::MatchFail:   return "MATCH_FAIL";
    }

    throw interpret_error("Unknown stack machine instruction", instruction.position);
}

void Program::print(std::ostream& output) const {
    for (const auto& instruction : instructions_) {
        output << to_string(instruction) << '\n';
    }

    output.flush();
}

Program Program::read(std::istream& input) {
    Program program;
    std::string line;
    int line_number = 0;
    while (std::getline(input, line)) {
        ++line_number;
        std::istringstream source(line);
        std::string opcode;
        if (!(source >> opcode)) continue;

        Instruction instruction;
        instruction.position = Pos(line_number, 1);
        bool valid = true;
        if (opcode == "CONST") {
            instruction.opcode = EOpcode::Const;
            valid = static_cast<bool>(source >> instruction.value);
        } else if (opcode == "LD" || opcode == "ST" || opcode == "DECLARE") {
            if (opcode == "LD") instruction.opcode = EOpcode::Ld;
            if (opcode == "ST") instruction.opcode = EOpcode::St;
            if (opcode == "DECLARE") instruction.opcode = EOpcode::Declare;
            valid = read_name(source, instruction.name);
        } else if (opcode == "LABEL" || opcode == "JMP" || opcode == "JZ" || opcode == "JNZ") {
            if (opcode == "LABEL") instruction.opcode = EOpcode::Label;
            if (opcode == "JMP") instruction.opcode = EOpcode::Jmp;
            if (opcode == "JZ") instruction.opcode = EOpcode::Jz;
            if (opcode == "JNZ") instruction.opcode = EOpcode::Jnz;
            valid = static_cast<bool>(source >> instruction.name);
        } else if (opcode == "BINOP") {
            instruction.opcode = EOpcode::Binop;
            valid = static_cast<bool>(source >> instruction.op);
            valid = valid && ValueOps::IsOperator(instruction.op);
        } else if (opcode == "ARRAY") {
            instruction.opcode = EOpcode::Array;
            valid = source >> instruction.value && instruction.value >= 0;
        } else if (opcode == "SEXP") {
            instruction.opcode = EOpcode::Sexp;
            valid = read_quoted(source, instruction.text);
            if (valid && (source >> std::ws).peek() == ',') source.get();
            valid = valid && static_cast<bool>(source >> instruction.value) && instruction.value >= 0;
        } else if (opcode == "STRING") {
            instruction.opcode = EOpcode::String;
            valid = read_quoted(source, instruction.text);
        } else if (opcode == "LENGTH") {
            instruction.opcode = EOpcode::Length;
        } else if (opcode == "ELEM") {
            instruction.opcode = EOpcode::Elem;
        } else if (opcode == "SET") {
            instruction.opcode = EOpcode::Set;
        } else if (opcode == "ELEM_KEEP") {
            instruction.opcode = EOpcode::ElemKeep;
        } else if (opcode == "FIELD") {
            instruction.opcode = EOpcode::Field;
        } else if (opcode == "PATT") {
            instruction.opcode = EOpcode::Patt;
            source >> instruction.op;
            if (instruction.op == "Tag") {
                valid = read_quoted(source, instruction.text) &&
                    (source >> instruction.value) && instruction.value >= 0;
            } else {
                valid = instruction.op == "#int" || instruction.op == "#string" ||
                    instruction.op == "#array" || instruction.op == "#sexp";
            }
        } else if (opcode == "DUP") {
            instruction.opcode = EOpcode::Dup;
        } else if (opcode == "DROP") {
            instruction.opcode = EOpcode::Drop;
        } else if (opcode == "SCOPE") {
            instruction.opcode = EOpcode::Scope;
        } else if (opcode == "ENTER") {
            instruction.opcode = EOpcode::Enter;
        } else if (opcode == "LEAVE") {
            instruction.opcode = EOpcode::Leave;
        } else if (opcode == "FUN") {
            instruction.opcode = EOpcode::Function;
            valid = read_name(source, instruction.name) && (source >> instruction.text);
            if (valid) {
                nlohmann::json parameters;
                source >> parameters;
                instruction.parameters = parameters.get<std::vector<std::string>>();
            }
        } else if (opcode == "CALL" || opcode == "CALL_STMT") {
            instruction.opcode = opcode == "CALL" ? EOpcode::Call : EOpcode::CallStmt;
            valid = read_name(source, instruction.name) && (source >> instruction.value) && instruction.value >= 0;
        } else if (opcode == "RETURN") {
            instruction.opcode = EOpcode::Return;
        } else if (opcode == "MATCH") {
            instruction.opcode = EOpcode::Match;
            nlohmann::json pattern;
            source >> pattern;
            instruction.pattern = Pattern::from_json(pattern);
            instruction.pattern->validate_bindings(instruction.position);
        } else if (opcode == "MATCH_FAIL") {
            instruction.opcode = EOpcode::MatchFail;
        } else if (opcode == "READ") {
            instruction.opcode = EOpcode::Read;
        } else if (opcode == "WRITE") {
            instruction.opcode = EOpcode::Write;
        } else {
            valid = false;
        }

        std::string extra;
        if (!valid || (source >> extra)) {
            throw ast_error("Invalid stack machine instruction: " + line, instruction.position);
        }
        program.emit(std::move(instruction));
    }
    if (input.bad()) {
        throw ast_error("Cannot read stack machine program");
    }
    return program;
}

}
}

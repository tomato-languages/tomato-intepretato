#include "interpreter/interpreter.h"
#include "ast/control.h"

namespace NTomatoInterpretato {

void Interpreter::interpret(const NAst::AST& ast) {
    env_.clear();
    try {
        for (const auto& stmt : ast) stmt->execute(env_);
    } catch (const NAst::ReturnValue&) {
        throw interpret_error("Return outside a function");
    }
}

}

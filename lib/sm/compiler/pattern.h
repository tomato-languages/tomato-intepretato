#pragma once
#include "sm/program/program.h"

namespace NTomatoInterpretato::NSm {

// Consume one candidate on either path. The caller owns the branch scope
// and discards any partial bindings when execution jumps to failure.
void CompilePattern(Program& program, const Pattern& pattern, const std::string& failure);

}

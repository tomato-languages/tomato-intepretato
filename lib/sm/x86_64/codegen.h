#pragma once

#include <string>
#include "sm/program/program.h"

namespace NTomatoInterpretato::NSm {

std::string GenerateX86_64(const Program& program, const std::string& result_name = {});

}

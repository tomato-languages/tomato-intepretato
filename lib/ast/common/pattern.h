#pragma once
#include <optional>
#include <unordered_map>
#include <nlohmann/json_fwd.hpp>
#include "ast/common/value.h"

namespace NTomatoInterpretato {

struct Pattern {
    enum class Kind { Any, Bind, Char, String, Array, Sexp, List, Cons, Type };
    Kind kind;
    std::string text;
    Integer character = 0;
    std::vector<Pattern> children;

    using Bindings = std::unordered_map<std::string, Value>;
    void validate_bindings(Pos position = {}) const;
    std::optional<Bindings> match(const Value& value) const;
    nlohmann::json json() const;
    static Pattern from_json(const nlohmann::json& json, int depth = 0);
};

}

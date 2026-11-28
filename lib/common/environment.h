#pragma once
#include <cstddef>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "ast/common/value.h"

namespace NTomatoInterpretato {

template<class Function>
class LexicalEnvironment {
public:
    void clear() {
        frames_.clear();
        frames_.emplace_back();
    }

    std::size_t size() const { return frames_.size(); }
    std::size_t current() const { return size() - 1; }
    void enter(std::size_t parent) { frames_.push_back(Frame{.parent = parent}); }
    void restore(std::size_t size) { frames_.resize(size); }

    Value load(const std::string& name, Pos position = {}) const {
        for (std::size_t i = current(); ; i = frames_[i].parent) {
            auto found = frames_[i].variables.find(name);
            if (found != frames_[i].variables.end()) return found->second;
            if (i == 0) break;
        }
        if (name == "nil") return ValueOps::MakeSexp(name, {});
        throw interpret_error("Variable '" + name + "' is not defined", position);
    }

    void store(const std::string& name, Value value) {
        for (std::size_t i = current(); ; i = frames_[i].parent) {
            auto found = frames_[i].variables.find(name);
            if (found != frames_[i].variables.end()) {
                found->second = std::move(value);
                return;
            }
            if (i == 0) break;
        }
        frames_.front().variables.emplace(name, std::move(value));
    }

    void declare(const std::string& name, Value value) {
        if (!frames_.back().variables.emplace(name, std::move(value)).second) {
            throw interpret_error("Variable '" + name + "' is already declared");
        }
    }

    void define(const std::string& name, Function function) {
        if (!frames_.back().functions.emplace(name, std::move(function)).second) {
            throw interpret_error("Function '" + name + "' is already declared");
        }
    }

    std::optional<std::pair<Function, std::size_t>> find_function(const std::string& name) const {
        for (std::size_t i = current(); ; i = frames_[i].parent) {
            auto found = frames_[i].functions.find(name);
            if (found != frames_[i].functions.end()) return std::pair{found->second, i};
            if (i == 0) break;
        }
        return std::nullopt;
    }

private:
    struct Frame {
        std::size_t parent = 0;
        std::unordered_map<std::string, Value> variables;
        std::unordered_map<std::string, Function> functions;
    };

    std::vector<Frame> frames_{1};
};

}

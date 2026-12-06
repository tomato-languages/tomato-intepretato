#include "ast/common/pattern.h"
#include <nlohmann/json.hpp>

namespace NTomatoInterpretato {

namespace {

using Kind = Pattern::Kind;
using Json = nlohmann::json;

bool match_value(const Pattern& pattern, const Value& value, Pattern::Bindings& bindings);

bool match_elements(const std::vector<Pattern>& patterns, const std::vector<Value>& values,
                    Pattern::Bindings& bindings) {
    if (patterns.size() != values.size()) return false;
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (!match_value(patterns[i], values[i], bindings)) return false;
    }
    return true;
}

bool match_value(const Pattern& pattern, const Value& value, Pattern::Bindings& bindings) {
    switch (pattern.kind) {
        case Kind::Any:
            return true;
        case Kind::Bind:
            if (!pattern.children.empty() && !match_value(pattern.children.front(), value, bindings)) return false;
            if (!bindings.emplace(pattern.text, value).second) {
                throw interpret_error("Duplicate pattern binding: " + pattern.text);
            }
            return true;
        case Kind::Char: {
            auto number = std::get_if<Integer>(&value.data);
            return number && *number == pattern.character;
        }
        case Kind::String: {
            auto text = std::get_if<StringRef>(&value.data);
            return text && **text == pattern.text;
        }
        case Kind::Array: {
            auto array = std::get_if<ArrayRef>(&value.data);
            return array && match_elements(pattern.children, (*array)->elements, bindings);
        }
        case Kind::Sexp: {
            auto sexp = std::get_if<SexpRef>(&value.data);
            return sexp && (*sexp)->tag == pattern.text &&
                   match_elements(pattern.children, (*sexp)->elements, bindings);
        }
        case Kind::List: {
            const auto sexp = std::get_if<SexpRef>(&value.data);
            if (sexp && (*sexp)->tag == "list") {
                return match_elements(pattern.children, (*sexp)->elements, bindings);
            }
            const Value* tail = &value;
            for (std::size_t i = 0; i < pattern.children.size(); ++i) {
                auto cell = std::get_if<SexpRef>(&tail->data);
                if (!cell || (*cell)->tag != "cons") return false;
                const auto& elements = (*cell)->elements;
                if (elements.empty() || elements.size() > 2 ||
                    !match_value(pattern.children[i], elements.front(), bindings)) return false;
                if (elements.size() == 1) return i + 1 == pattern.children.size();
                tail = &elements.back();
            }
            auto end = std::get_if<SexpRef>(&tail->data);
            return end && (*end)->tag == "nil" && (*end)->elements.empty();
        }
        case Kind::Cons: {
            Value cons = ValueOps::ListToCons(value);
            auto cell = std::get_if<SexpRef>(&cons.data);
            if (!cell || (*cell)->tag != "cons") return false;
            const auto& elements = (*cell)->elements;
            if (elements.size() == 1) {
                return match_value(pattern.children[0], elements.front(), bindings) &&
                       match_value(pattern.children[1], ValueOps::MakeSexp("nil", {}), bindings);
            }
            return match_elements(pattern.children, elements, bindings);
        }
        case Kind::Type:
            if (pattern.text == "int") return std::holds_alternative<Integer>(value.data);
            if (pattern.text == "string") return std::holds_alternative<StringRef>(value.data);
            if (pattern.text == "array") return std::holds_alternative<ArrayRef>(value.data);
            return std::holds_alternative<SexpRef>(value.data);
    }
    return false;
}

std::vector<Pattern> read_children(const Json& items, int depth) {
    if (!items.is_array()) throw ast_error("Expected an array of patterns");
    std::vector<Pattern> result;
    for (const auto& item : items) result.push_back(Pattern::from_json(item, depth + 1));
    return result;
}

}

std::optional<Pattern::Bindings> Pattern::match(const Value& value) const {
    Bindings bindings;
    if (match_value(*this, value, bindings)) return bindings;
    return std::nullopt;
}

Json Pattern::json() const {
    Json items = Json::array();
    for (const auto& child : children) items.push_back(child.json());
    switch (kind) {
        case Kind::Any: return "_";
        case Kind::Bind:
            if (children.empty()) return {{"bind", text}};
            return {{"bind", text}, {"pattern", std::move(items.front())}};
        case Kind::Char: return {{"char", character}};
        case Kind::String: {
            Json literal = {{"string", text}};
            try {
                literal.dump();
                return literal;
            } catch (const Json::type_error&) {
                const std::vector<unsigned char> bytes(text.begin(), text.end());
                return {{"string_bytes", bytes}};
            }
        }
        case Kind::Array: return {{"array", std::move(items)}};
        case Kind::Sexp: return {{"sexp", {{"tag", text}, {"args", std::move(items)}}}};
        case Kind::List: return {{"list", std::move(items)}};
        case Kind::Cons: return {{"cons", std::move(items)}};
        case Kind::Type: return {{"type", text}};
    }
    throw ast_error("Unknown pattern kind");
}

Pattern Pattern::from_json(const Json& json, int depth) {
    if (depth > kMaxNestingDepth) throw ast_error("Pattern is nested too deeply");
    if (json == "_") return {Kind::Any};
    if (json.contains("bind")) {
        auto name = json.at("bind").get<std::string>();
        if (name.empty()) throw ast_error("Invalid pattern binding");
        Pattern pattern{Kind::Bind, std::move(name)};
        if (json.contains("pattern")) pattern.children.push_back(from_json(json.at("pattern"), depth + 1));
        return pattern;
    }
    if (json.contains("char")) {
        const auto& character = json.at("char");
        if (!character.is_number_integer() || character < 0 || character > 255) {
            throw ast_error("Expected a character code in [0, 255]");
        }
        return {.kind = Kind::Char, .character = character.get<Integer>()};
    }
    if (json.contains("string_bytes")) {
        const auto& bytes = json.at("string_bytes");
        if (!bytes.is_array()) throw ast_error("Expected string bytes");
        std::string text;
        for (const auto& byte : bytes) {
            if (!byte.is_number_integer() || byte < 0 || byte > 255) {
                throw ast_error("Expected a string byte in [0, 255]");
            }
            text += static_cast<char>(byte.get<unsigned char>());
        }
        return {Kind::String, std::move(text)};
    }
    if (json.contains("string")) return {Kind::String, json.at("string").get<std::string>()};
    if (json.contains("array")) return {.kind = Kind::Array, .children = read_children(json.at("array"), depth)};
    if (json.contains("list")) return {.kind = Kind::List, .children = read_children(json.at("list"), depth)};
    if (json.contains("cons")) {
        auto parts = read_children(json.at("cons"), depth);
        if (parts.size() != 2) throw ast_error("Expected two subpatterns for ':'");
        return {.kind = Kind::Cons, .children = std::move(parts)};
    }
    if (json.contains("sexp")) {
        const auto& sexp = json.at("sexp");
        return {Kind::Sexp, sexp.at("tag").get<std::string>(), 0, read_children(sexp.at("args"), depth)};
    }
    if (json.contains("type")) {
        auto type = json.at("type").get<std::string>();
        if (type != "int" && type != "string" && type != "array" && type != "sexp") {
            throw ast_error("Unknown pattern type: " + type);
        }
        return {Kind::Type, std::move(type)};
    }
    throw ast_error("Unknown pattern: " + json.dump());
}

}

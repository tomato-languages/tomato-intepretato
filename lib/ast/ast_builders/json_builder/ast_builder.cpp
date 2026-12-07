#include "ast/ast_builders/json_builder/ast_builder.h"
#include <limits>

namespace NTomatoInterpretato::NAst {

using Json = nlohmann::json;

namespace {

void check_depth(int depth) {
    if (depth > kMaxNestingDepth) throw ast_error("Program is nested too deeply");
}

std::string describe(const Json& json) {
    if (json.is_array()) return "array";
    if (!json.is_object()) return json.dump();
    std::string keys;
    for (auto it = json.begin(); it != json.end(); ++it) {
        if (!keys.empty()) keys += ", ";
        keys += it.key();
    }
    return "object with keys: " + keys;
}

}

AST JsonAstBuilder::build(const Json& json) const {
    AST body;
    build_body(json.contains("program") ? json.at("program") : json, body, 0);
    return body;
}

void JsonAstBuilder::build_body(const Json& json, AST& body, int depth) const {
    check_depth(depth);
    const Json* current = &json;
    while (current->contains("seq") && !current->at("seq").is_array()) {
        const auto& seq = current->at("seq");
        build_body(seq.at("left"), body, depth + 1);
        current = &seq.at("right");
    }
    if (current->is_array()) {
        for (const auto& stmt : *current) build_body(stmt, body, depth + 1);
    } else if (current->contains("seq")) {
        build_body(current->at("seq"), body, depth + 1);
    } else {
        body.push_back(build_stmt(*current, depth));
    }
}

AST JsonAstBuilder::build_scope(const Json& json, int depth) const {
    check_depth(depth);
    AST body;
    if (json.contains("decls")) {
        const auto& declarations = json.at("decls");
        if (!declarations.is_array()) throw ast_error("Expected an array of declarations");
        for (const auto& declaration : declarations) {
            if (declaration.contains("var")) {
                const auto& variable = declaration.at("var");
                ExprNode init;
                if (variable.contains("init") && !variable.at("init").is_null()) {
                    init = build_expr(variable.at("init"), depth + 1);
                }
                body.push_back(std::make_unique<VarDecl>(variable.at("name").get<std::string>(), std::move(init)));
            } else if (declaration.contains("fun")) {
                const auto& function = declaration.at("fun");
                auto parameters = function.at("params").get<std::vector<std::string>>();
                auto sorted = parameters;
                std::sort(sorted.begin(), sorted.end());
                if (std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end()) {
                    throw ast_error("Duplicate function parameter");
                }
                body.push_back(std::make_unique<FunctionDecl>(function.at("name").get<std::string>(),
                    std::move(parameters), build_scope(function.at("body"), depth + 1)));
            } else {
                throw ast_error("Unknown declaration: " + describe(declaration));
            }
        }
    }
    build_body(json.at("body"), body, depth + 1);
    return body;
}

std::unique_ptr<CallExpr> JsonAstBuilder::build_call(const Json& json, int depth) const {
    const auto& args = json.at("args");
    if (!args.is_array()) throw ast_error("Expected an array of arguments");
    std::vector<ExprNode> arguments;
    for (const auto& arg : args) arguments.push_back(build_expr(arg, depth + 1));
    return std::make_unique<CallExpr>(json.at("name").get<std::string>(), std::move(arguments), Pos());
}

StmtNode JsonAstBuilder::build_stmt(const Json& json, int depth) const {
    if (json == "skip" || json.contains("skip")) return std::make_unique<SkipStmt>();
    if (json.contains("read")) {
        return std::make_unique<ReadStmt>(json.at("read").get<std::string>(), input_);
    }
    if (json.contains("write")) {
        return std::make_unique<WriteStmt>(build_expr(json.at("write"), depth + 1), output_);
    }
    if (json.contains("assn")) {
        const auto& assign = json.at("assn");
        return std::make_unique<AssignStmt>(assign.at("dst").get<std::string>(),
            build_expr(assign.at("src"), depth + 1));
    }
    if (json.contains("set")) {
        const auto& set = json.at("set");
        const auto op = set.value("op", std::string{});
        if (!op.empty() && !ValueOps::IsOperator(op)) throw ast_error("Unknown binary operator: " + op);
        return std::make_unique<SetElemStmt>(build_expr(set.at("dst"), depth + 1),
            build_expr(set.at("idx"), depth + 1), build_expr(set.at("value"), depth + 1), op);
    }
    if (json.contains("if")) {
        const auto& branch = json.at("if");
        AST then_body, else_body;
        build_body(branch.at("then"), then_body, depth + 1);
        if (branch.contains("else") && !branch.at("else").is_null()) {
            build_body(branch.at("else"), else_body, depth + 1);
        }
        return std::make_unique<IfStmt>(build_expr(branch.at("cond"), depth + 1),
            std::move(then_body), std::move(else_body));
    }
    if (json.contains("switch")) {
        const auto& selection = json.at("switch");
        const auto& branches = selection.at("branches");
        if (!branches.is_array() || branches.empty()) throw ast_error("Expected switch branches");
        std::vector<SwitchCase> cases;
        for (const auto& branch : branches) {
            AST body;
            build_body(branch.at("body"), body, depth + 1);
            if (body.empty()) throw ast_error("Switch case must contain a statement");
            auto pattern = Pattern::from_json(branch.at("pattern"));
            pattern.validate_bindings();
            cases.push_back({std::move(pattern), std::move(body)});
        }
        return std::make_unique<SwitchStmt>(build_expr(selection.at("expr"), depth + 1), std::move(cases));
    }
    if (json.contains("scope")) {
        return std::make_unique<ScopeStmt>(build_scope(json.at("scope"), depth + 1));
    }
    if (json.contains("call")) {
        return std::make_unique<CallStmt>(build_call(json.at("call"), depth + 1));
    }
    if (json.contains("return")) {
        const auto& value = json.at("return");
        ExprNode result;
        if (!value.is_null()) result = build_expr(value, depth + 1);
        return std::make_unique<ReturnStmt>(std::move(result));
    }
    if (json.contains("while")) {
        const auto& loop = json.at("while");
        AST body;
        build_body(loop.at("body"), body, depth + 1);
        return std::make_unique<WhileStmt>(build_expr(loop.at("cond"), depth + 1), std::move(body));
    }
    if (json.contains("do")) {
        const auto& loop = json.at("do");
        AST body;
        build_body(loop.at("body"), body, depth + 1);
        return std::make_unique<DoWhileStmt>(std::move(body), build_expr(loop.at("cond"), depth + 1));
    }
    if (json.contains("for")) {
        const auto& loop = json.at("for");
        AST init, step, body;
        build_body(loop.at("init"), init, depth + 1);
        build_body(loop.at("step"), step, depth + 1);
        build_body(loop.at("body"), body, depth + 1);
        return std::make_unique<ForStmt>(std::move(init), build_expr(loop.at("cond"), depth + 1),
            std::move(step), std::move(body));
    }
    throw ast_error("Unknown statement: " + describe(json));
}

ExprNode JsonAstBuilder::build_expr(const Json& json, int depth) const {
    check_depth(depth);
    if (json.contains("const")) {
        const auto& value = json.at("const");
        if (!value.is_number_integer() || (value.is_number_unsigned() &&
            value.get<std::uint64_t>() > static_cast<std::uint64_t>(std::numeric_limits<Integer>::max()))) {
            throw ast_error("Expected a 64-bit integer: " + describe(value));
        }
        return std::make_unique<NumberExpr>(value.get<Integer>());
    }
    if (json.contains("string")) {
        std::string text = json.at("string").get<std::string>();
        if (text.size() >= 2 && text.front() == '"' && text.back() == '"') text = text.substr(1, text.size() - 2);
        return std::make_unique<StringExpr>(text);
    }
    if (json.contains("array")) {
        const auto& items = json.at("array");
        if (!items.is_array() || items.empty()) throw ast_error("Expected a non-empty array: " + describe(items));
        std::vector<ExprNode> elements;
        elements.reserve(items.size());
        for (const auto& item : items) elements.push_back(build_expr(item, depth + 1));
        return std::make_unique<ArrayExpr>(std::move(elements));
    }
    if (json.contains("sexp")) {
        const auto& sexp = json.at("sexp");
        const std::string tag = sexp.at("tag").get<std::string>();
        const auto& items = sexp.at("args");
        if (!items.is_array()) throw ast_error("Expected S-expression arguments: " + describe(items));
        std::vector<ExprNode> elements;
        elements.reserve(items.size());
        for (const auto& item : items) elements.push_back(build_expr(item, depth + 1));
        return std::make_unique<SexpExpr>(tag, std::move(elements));
    }
    if (json.contains("list")) {
        const auto& items = json.at("list");
        if (!items.is_array()) throw ast_error("Expected S-expression list: " + describe(items));
        std::vector<ExprNode> elements;
        elements.reserve(items.size());
        for (const auto& item : items) elements.push_back(build_expr(item, depth + 1));
        return std::make_unique<SexpExpr>("list", std::move(elements));
    }
    if (json.contains("elem")) {
        return std::make_unique<ElemExpr>(build_expr(json.at("elem"), depth + 1),
            build_expr(json.at("index"), depth + 1));
    }
    if (json.contains("length")) {
        return std::make_unique<LengthExpr>(build_expr(json.at("length"), depth + 1));
    }
    if (json.contains("var")) {
        return std::make_unique<VariableExpr>(json.at("var").get<std::string>(), Pos());
    }
    if (json.contains("call")) return build_call(json.at("call"), depth + 1);
    if (json.contains("binop")) {
        std::string op = json.at("binop").get<std::string>();
        if (!ValueOps::IsOperator(op)) throw ast_error("Unknown binary operator: " + op);
        return std::make_unique<BinaryOpExpr>(op, build_expr(json.at("left"), depth + 1),
            build_expr(json.at("right"), depth + 1), Pos());
    }
    throw ast_error("Unknown expression: " + describe(json));
}

}

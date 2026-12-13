#include "ast/ast_builders/script_builder/parser/parser.h"
#include <charconv>
#include <unordered_set>
#include <utility>

namespace NTomatoInterpretato::NAst {

namespace {

int precedence(const std::string& op) {
    if (op == "!!") return 1;
    if (op == "&&") return 2;
    if (op == "==" || op == "!=") return 3;
    if (op == "<" || op == ">" || op == "<=" || op == ">=") return 4;
    if (op == ":") return 5;
    if (op == "+" || op == "-") return 6;
    if (op == "*" || op == "/" || op == "%") return 7;
    return 0;
}

bool keyword(const std::string& text) {
    static const std::unordered_set<std::string> words{
        "read", "write", "if", "elif", "else", "while", "do", "for", "skip", "switch", "case", "var", "fun", "return"
    };
    return words.contains(text);
}

bool lower_name(const Token& token) {
    return token.kind == Token::Kind::Identifier && token.text.front() >= 'a' &&
           token.text.front() <= 'z' && !keyword(token.text);
}

bool symbol(const Token& token, std::string_view text) {
    return token.kind == Token::Kind::Symbol && token.text == text;
}

bool starts_expression(const Token& token) {
    return (token.kind == Token::Kind::Identifier && !keyword(token.text)) ||
        token.kind == Token::Kind::Number || token.kind == Token::Kind::Character ||
        token.kind == Token::Kind::String || (token.kind == Token::Kind::Symbol &&
        (token.text == "(" || token.text == "[" || token.text == "{"));
}

class DepthGuard {
public:
    DepthGuard(int& depth, Pos position) : depth_(depth) {
        if (depth_ >= kMaxNestingDepth) throw ast_error("Program is nested too deeply", position);
        ++depth_;
    }
    ~DepthGuard() { --depth_; }
    DepthGuard(const DepthGuard&) = delete;
    DepthGuard& operator=(const DepthGuard&) = delete;

private:
    int& depth_;
};

}

void Parser::advance() {
    if (probe_ != 0) {
        token_ = peek();
        ++probe_;
    } else if (lookahead_.empty()) {
        token_ = lexer_.next();
    } else {
        token_ = std::move(lookahead_.front());
        lookahead_.pop_front();
    }
}

const Token& Parser::peek(std::size_t distance) {
    distance += probe_;
    while (lookahead_.size() < distance) lookahead_.push_back(lexer_.next());
    return lookahead_[distance - 1];
}

bool Parser::return_separator() {
    const Token& next = peek();
    if (!starts_expression(next)) return true;
    if (symbol(next, "{") || (lower_name(next) && symbol(peek(2), "("))) {
        throw ast_error("Ambiguous ':' after return. Parenthesize the list expression or use ';' before the next statement",
            token_.position);
    }
    if (!lower_name(next)) return false;

    // Parse a potential assignment target with the same grammar as statement().
    // Keep the tokens for the actual statement or the right operand of ':'.
    auto colon = std::exchange(token_, next);
    probe_ = 1;
    postfix();
    const bool assignment = at("=") ||
        (token_.kind == Token::Kind::Symbol && ValueOps::IsOperator(token_.text) && symbol(peek(), "="));
    probe_ = 0;
    token_ = std::move(colon);
    return assignment;
}

bool Parser::at(std::string_view text) const {
    return token_.kind != Token::Kind::End && token_.kind != Token::Kind::String && token_.text == text;
}

bool Parser::accept(std::string_view text) {
    if (!at(text)) return false;
    advance();
    return true;
}

void Parser::expect(std::string_view text) {
    if (!accept(text)) throw ast_error("Expected '" + std::string(text) + "', got '" + token_.text + "'", token_.position);
}

std::string Parser::identifier() {
    if (!lower_name(token_)) {
        throw ast_error("Expected variable name", token_.position);
    }
    std::string name = token_.text;
    advance();
    return name;
}

AST Parser::parse() {
    if (!at("{")) throw ast_error("Program must start with '{'", token_.position);
    AST ast = block(false);
    if (token_.kind != Token::Kind::End) throw ast_error("Unexpected token after program", token_.position);
    return ast;
}

AST Parser::body() {
    DepthGuard guard(depth_, token_.position);
    if (at("{")) return block(true);
    AST ast;
    ast.push_back(statement());
    return ast;
}

AST Parser::block(bool scoped) {
    DepthGuard guard(depth_, token_.position);
    expect("{");
    AST ast;
    declarations(ast);
    bool has_declarations = !ast.empty();
    if (at("}")) throw ast_error("Block must contain a statement", token_.position);
    do {
        if (token_.kind == Token::Kind::End) throw ast_error("Expected '}'", token_.position);
        auto part = body();
        for (auto& stmt : part) ast.push_back(std::move(stmt));
    } while (!accept("}"));
    if (!scoped || !has_declarations) return ast;
    AST wrapper;
    wrapper.push_back(std::make_unique<ScopeStmt>(std::move(ast)));
    return wrapper;
}

void Parser::declarations(AST& ast) {
    while (true) {
        if (accept("var")) {
            int bare_name_line = 0;
            do {
                const int name_line = token_.position.line;
                auto name = identifier();
                ExprNode init;
                if (accept("=")) init = expression();
                bare_name_line = init ? 0 : name_line;
                ast.push_back(std::make_unique<VarDecl>(std::move(name), std::move(init)));
            } while (accept(","));
            if (!accept(";") && (bare_name_line == 0 || token_.position.line <= bare_name_line)) expect(";");
        } else if (accept("fun")) {
            auto name = identifier();
            expect("(");
            std::vector<std::string> parameters;
            if (!at(")")) {
                do {
                    auto parameter = identifier();
                    if (std::find(parameters.begin(), parameters.end(), parameter) != parameters.end()) {
                        throw ast_error("Duplicate function parameter: " + parameter, token_.position);
                    }
                    parameters.push_back(std::move(parameter));
                } while (accept(","));
            }
            expect(")");
            ast.push_back(std::make_unique<FunctionDecl>(std::move(name), std::move(parameters), block(false)));
            expect(";");
        } else {
            return;
        }
    }
}

StmtNode Parser::switch_stmt() {
    expect("(");
    auto subject = expression();
    expect(")");
    expect("{");
    std::vector<SwitchCase> cases;
    do {
        expect("case");
        const Pos position = token_.position;
        auto arm = pattern();
        arm.validate_bindings(position);
        expect("->");
        AST statements;
        do {
            auto part = body();
            for (auto& stmt : part) statements.push_back(std::move(stmt));
        } while (!at("|") && !at("}"));
        cases.push_back({std::move(arm), std::move(statements)});
    } while (accept("|"));
    expect("}");
    accept(";");
    return std::make_unique<SwitchStmt>(std::move(subject), std::move(cases));
}

Pattern Parser::pattern() {
    DepthGuard guard(depth_, token_.position);
    auto head = pattern_primary();
    if (!accept(":")) return head;
    std::vector<Pattern> parts;
    parts.push_back(std::move(head));
    parts.push_back(pattern());
    return {.kind = Pattern::Kind::Cons, .children = std::move(parts)};
}

std::vector<Pattern> Parser::patterns(std::string_view end) {
    std::vector<Pattern> items;
    if (!at(end)) {
        do {
            items.push_back(pattern());
        } while (accept(","));
    }
    expect(end);
    return items;
}

Pattern Parser::pattern_primary() {
    using Kind = Pattern::Kind;
    if (accept("_")) return {Kind::Any};
    if (accept("[")) return {.kind = Kind::Array, .children = patterns("]")};
    if (accept("{")) return {.kind = Kind::List, .children = patterns("}")};
    if (accept("(")) {
        auto result = pattern();
        expect(")");
        return result;
    }
    if (accept("#")) {
        auto type = identifier();
        if (type != "array" && type != "int" && type != "string" && type != "sexp") {
            throw ast_error("Unknown pattern type: " + type, token_.position);
        }
        return {Kind::Type, std::move(type)};
    }
    if (token_.kind == Token::Kind::String) {
        Pattern result{Kind::String, token_.text};
        advance();
        return result;
    }
    if (token_.kind == Token::Kind::Character) {
        Pattern result{.kind = Kind::Char, .character = std::stoi(token_.text)};
        advance();
        return result;
    }
    if (token_.kind == Token::Kind::Identifier && token_.text.front() >= 'A' && token_.text.front() <= 'Z') {
        Pattern result{Kind::Sexp, token_.text};
        advance();
        if (accept("(")) result.children = patterns(")");
        return result;
    }
    Pattern result{Kind::Bind, identifier()};
    if (accept("@")) result.children.push_back(pattern());
    return result;
}

StmtNode Parser::branch() {
    DepthGuard guard(depth_, token_.position);
    expect("(");
    auto condition = expression();
    expect(")");
    auto then_body = body();
    AST else_body;
    if (accept("elif")) else_body.push_back(branch());
    else if (accept("else")) else_body = body();
    return std::make_unique<IfStmt>(std::move(condition), std::move(then_body), std::move(else_body));
}

StmtNode Parser::statement() {
    if (accept("if")) return branch();
    if (accept("switch")) return switch_stmt();
    if (accept("return")) {
        ExprNode value;
        if (starts_expression(token_) && !(lower_name(token_) && symbol(peek(), "="))) {
            value = expression(1, true);
        }
        accept(":");
        accept(";");
        return std::make_unique<ReturnStmt>(std::move(value));
    }
    if (accept("while")) {
        expect("(");
        auto condition = expression();
        expect(")");
        return std::make_unique<WhileStmt>(std::move(condition), body());
    }
    if (accept("do")) {
        auto loop_body = body();
        expect("while");
        expect("(");
        auto condition = expression();
        expect(")");
        accept(";");
        return std::make_unique<DoWhileStmt>(std::move(loop_body), std::move(condition));
    }
    if (accept("for")) {
        expect("(");
        auto init = body();
        auto condition = expression();
        expect(";");
        auto step = body();
        expect(")");
        return std::make_unique<ForStmt>(std::move(init), std::move(condition), std::move(step), body());
    }
    if (accept("skip")) {
        accept(";");
        return std::make_unique<SkipStmt>();
    }
    if (accept("read")) {
        expect("(");
        auto name = identifier();
        expect(")");
        accept(";");
        return std::make_unique<ReadStmt>(name, input_);
    }
    if (accept("write")) {
        expect("(");
        auto value = expression();
        expect(")");
        accept(";");
        return std::make_unique<WriteStmt>(std::move(value), output_);
    }
    Pos position = token_.position;
    const bool starts_with_name = token_.kind == Token::Kind::Identifier;
    auto target = postfix();
    if (auto* call = dynamic_cast<CallExpr*>(target.get())) {
        accept(";");
        target.release();
        return std::make_unique<CallStmt>(std::unique_ptr<CallExpr>(call));
    }
    auto* element = dynamic_cast<ElemExpr*>(target.get());
    auto* variable = starts_with_name ? dynamic_cast<VariableExpr*>(target.get()) : nullptr;
    if (element == nullptr && variable == nullptr) throw ast_error("Expected assignment target", position);
    std::string op;
    if (!accept("=")) {
        op = token_.text;
        if (token_.kind != Token::Kind::Symbol || !ValueOps::IsOperator(op)) {
            throw ast_error("Expected assignment", token_.position);
        }
        advance();
        expect("=");
    }
    auto value = expression();
    accept(";");
    if (element != nullptr) {
        return std::make_unique<SetElemStmt>(std::move(element->container), std::move(element->index),
            std::move(value), op);
    }
    std::string name = variable->var_name;
    if (!op.empty()) value = std::make_unique<BinaryOpExpr>(op, std::move(target), std::move(value), position);
    return std::make_unique<AssignStmt>(name, std::move(value));
}

ExprNode Parser::expression(int minimum, bool return_value) {
    DepthGuard guard(depth_, token_.position);
    auto left = postfix();
    while (token_.kind == Token::Kind::Symbol && precedence(token_.text) >= minimum) {
        auto op = token_;
        if (op.text == ":" && return_value && return_separator()) break;
        advance();
        auto right = expression(precedence(op.text) + (op.text == ":" ? 0 : 1), return_value);
        left = std::make_unique<BinaryOpExpr>(op.text, std::move(left), std::move(right), op.position);
    }
    return left;
}

ExprNode Parser::postfix() {
    auto value = primary();
    while (true) {
        Pos position = token_.position;
        if (accept("[")) {
            auto index = expression();
            expect("]");
            value = std::make_unique<ElemExpr>(std::move(value), std::move(index), position);
        } else if (accept(".")) {
            if (token_.kind != Token::Kind::Identifier || token_.text != "length") {
                throw ast_error("Expected 'length'", token_.position);
            }
            advance();
            value = std::make_unique<LengthExpr>(std::move(value), position);
        } else {
            return value;
        }
    }
}

std::vector<ExprNode> Parser::arguments(std::string_view end) {
    std::vector<ExprNode> items;
    if (!at(end)) {
        do {
            items.push_back(expression());
        } while (accept(","));
    }
    expect(end);
    return items;
}

ExprNode Parser::primary() {
    if (accept("(")) {
        auto value = expression();
        expect(")");
        return value;
    }
    if (token_.kind == Token::Kind::String) {
        auto node = std::make_unique<StringExpr>(token_.text, token_.position);
        advance();
        return node;
    }
    Pos start = token_.position;
    if (accept("[")) {
        if (at("]")) throw ast_error("Array must contain an element", token_.position);
        return std::make_unique<ArrayExpr>(arguments("]"), start);
    }
    if (accept("{")) return std::make_unique<SexpExpr>("list", arguments("}"), start);
    if (token_.kind == Token::Kind::Number || token_.kind == Token::Kind::Character) {
        Integer value;
        auto result = std::from_chars(token_.text.data(), token_.text.data() + token_.text.size(), value);
        if (result.ec != std::errc()) throw ast_error("Integer constant is out of range", token_.position);
        auto node = std::make_unique<NumberExpr>(value, token_.position);
        advance();
        return node;
    }
    if (token_.kind == Token::Kind::Identifier) {
        Pos position = token_.position;
        std::string name = token_.text;
        if (keyword(name)) throw ast_error("Expected variable name", position);
        advance();
        const bool constructor = name.front() >= 'A' && name.front() <= 'Z';
        if (accept("(")) {
            auto elements = arguments(")");
            if (constructor) return std::make_unique<SexpExpr>(name, std::move(elements), position);
            return std::make_unique<CallExpr>(std::move(name), std::move(elements), position);
        }
        if (constructor) {
            return std::make_unique<SexpExpr>(name, std::vector<ExprNode>(), position);
        }
        return std::make_unique<VariableExpr>(name, position);
    }
    Pos position = token_.position;
    return std::make_unique<VariableExpr>(identifier(), position);
}

}

#pragma once
#include <string_view>
#include <deque>
#include "ast/control.h"
#include "ast/ast_builders/script_builder/lexer/lexer.h"

namespace NTomatoInterpretato::NAst {

class Parser {
public:
    Parser(Lexer& lexer, std::istream& input, std::ostream& output)
        : lexer_(lexer), input_(input), output_(output), token_(lexer_.next()) {}
    AST parse();

private:
    Lexer& lexer_;
    std::istream& input_;
    std::ostream& output_;
    Token token_;
    std::deque<Token> lookahead_;
    // A nonzero cursor reads buffered tokens without consuming them.
    std::size_t probe_ = 0;
    int depth_ = 0;

    void advance();
    const Token& peek(std::size_t distance = 1);
    bool return_separator();
    bool at(std::string_view text) const;
    bool accept(std::string_view text);
    void expect(std::string_view text);
    std::string identifier();
    AST body();
    AST block(bool scoped);
    void declarations(AST& body);
    StmtNode switch_stmt();
    Pattern pattern();
    Pattern pattern_primary();
    std::vector<Pattern> patterns(std::string_view end);
    std::vector<ExprNode> arguments(std::string_view end);
    StmtNode statement();
    StmtNode branch();
    ExprNode expression(int minimum = 1, bool return_value = false);
    ExprNode postfix();
    ExprNode primary();
};

}

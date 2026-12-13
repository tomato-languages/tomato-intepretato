#pragma once
#include "ast/ast.h"

namespace NTomatoInterpretato::NAst {

class ScopeGuard {
public:
    ScopeGuard(Environment& env, std::size_t parent) : env_(env), size_(env.size()) {
        env_.enter(parent);
    }
    ~ScopeGuard() { env_.restore(size_); }
    ScopeGuard(const ScopeGuard&) = delete;
    ScopeGuard& operator=(const ScopeGuard&) = delete;

private:
    Environment& env_;
    std::size_t size_;
};

class ScopeStmt : public BaseStmt {
    AST body_;

public:
    explicit ScopeStmt(AST body) : body_(std::move(body)) {}

    void execute(Environment& env) const override {
        ScopeGuard scope(env, env.current());
        for (const auto& stmt : body_) stmt->execute(env);
    }

    void compile(NSm::Program& program) const override {
        program.emit_scope();
        for (const auto& stmt : body_) stmt->compile(program);
        program.emit_leave();
    }
};

class VarDecl : public BaseStmt {
    std::string name_;
    ExprNode init_;

public:
    VarDecl(std::string name, ExprNode init) : name_(std::move(name)), init_(std::move(init)) {}

    void execute(Environment& env) const override {
        env.declare(name_, init_ ? init_->evaluate(env) : Value{});
    }

    void compile(NSm::Program& program) const override {
        if (init_) init_->compile(program);
        else program.emit_const(0);
        program.emit_declare(name_);
    }
};

struct ReturnValue {
    Value value;
};

class ReturnStmt : public BaseStmt {
    ExprNode value_;

public:
    explicit ReturnStmt(ExprNode value) : value_(std::move(value)) {}

    void execute(Environment& env) const override {
        throw ReturnValue{value_ ? value_->evaluate(env) : Value{}};
    }

    void compile(NSm::Program& program) const override {
        if (value_) value_->compile(program);
        else program.emit_const(0);
        program.emit_return();
    }
};

class FunctionDecl : public BaseStmt {
    std::string name_;
    std::vector<std::string> parameters_;
    AST body_;

public:
    FunctionDecl(std::string name, std::vector<std::string> parameters, AST body)
        : name_(std::move(name)), parameters_(std::move(parameters)), body_(std::move(body)) {}

    void execute(Environment& env) const override {
        env.define(name_, this);
    }

    void compile(NSm::Program& program) const override {
        auto entry = program.new_label();
        auto end = program.new_label();
        program.emit_function(name_, entry, parameters_);
        program.emit_jump(end);
        program.emit_label(entry);
        for (const auto& stmt : body_) stmt->compile(program);
        program.emit_const(0);
        program.emit_return();
        program.emit_label(end);
    }

    Value call(Environment& env, std::size_t parent, std::vector<Value> args, Pos position) const {
        if (args.size() != parameters_.size()) {
            throw interpret_error("Wrong number of arguments for '" + name_ + "'", position);
        }
        if (env.size() >= static_cast<std::size_t>(kMaxNestingDepth)) {
            throw interpret_error("Function calls are nested too deeply", position);
        }
        ScopeGuard scope(env, parent);
        for (std::size_t i = 0; i < args.size(); ++i) {
            env.declare(parameters_[i], std::move(args[i]));
        }
        try {
            for (const auto& stmt : body_) stmt->execute(env);
        } catch (ReturnValue& result) {
            return std::move(result.value);
        }
        return Value{};
    }
};

class CallExpr : public BaseExpr {
    std::string name_;
    std::vector<ExprNode> args_;

public:
    CallExpr(std::string name, std::vector<ExprNode> args, Pos position)
        : BaseExpr(position), name_(std::move(name)), args_(std::move(args)) {
        int children_height = 0;
        for (const auto& arg : args_) children_height = std::max(children_height, arg->height);
        set_children_height(children_height);
    }

    Value evaluate(Environment& env) const override {
        std::vector<Value> values;
        values.reserve(args_.size());
        for (const auto& arg : args_) values.push_back(arg->evaluate(env));
        auto function = env.find_function(name_);
        if (!function) return ValueOps::LegacyConstructor(name_, std::move(values), position);
        return function->first->call(env, function->second, std::move(values), position);
    }

    void compile(NSm::Program& program) const override { compile_call(program, true); }

    void compile_call(NSm::Program& program, bool result) const {
        for (const auto& arg : args_) arg->compile(program);
        program.emit_call(name_, static_cast<Integer>(args_.size()), result, position);
    }
};

class CallStmt : public BaseStmt {
    std::unique_ptr<CallExpr> call_;

public:
    explicit CallStmt(std::unique_ptr<CallExpr> call) : call_(std::move(call)) {}

    void execute(Environment& env) const override { call_->evaluate(env); }

    void compile(NSm::Program& program) const override { call_->compile_call(program, false); }
};

struct SwitchCase {
    Pattern pattern;
    AST body;
};

class SwitchStmt : public BaseStmt {
    ExprNode value_;
    std::vector<SwitchCase> cases_;

    static void compile_pattern(NSm::Program& program, const Pattern& pattern, const std::string& failure) {
        using Kind = Pattern::Kind;
        if (pattern.kind == Kind::Any) {
            program.emit_drop();
            return;
        }

        const auto reject = program.new_label();
        const auto done = program.new_label();
        if (pattern.kind == Kind::Bind) {
            if (!pattern.children.empty()) {
                program.emit_dup();
                compile_pattern(program, pattern.children.front(), reject);
            }
            program.emit_declare(pattern.text);
        } else if (pattern.kind == Kind::List) {
            for (const auto& head : pattern.children) {
                program.emit_dup();
                program.emit_pattern_tag("cons", 2);
                program.emit_jump_if_zero(reject);
                program.emit_dup();
                program.emit_const(0);
                program.emit_field();
                compile_pattern(program, head, reject);
                program.emit_const(1);
                program.emit_field();
            }
            program.emit_dup();
            program.emit_pattern_tag("nil", 0);
            program.emit_jump_if_zero(reject);
            program.emit_drop();
        } else {
            program.emit_dup();
            switch (pattern.kind) {
                case Kind::Char: program.emit_pattern_type("int"); break;
                case Kind::String: program.emit_pattern_type("string"); break;
                case Kind::Type: program.emit_pattern_type(pattern.text); break;
                case Kind::Array: program.emit_pattern_type("array"); break;
                case Kind::Sexp:
                    program.emit_pattern_tag(pattern.text, static_cast<Integer>(pattern.children.size()));
                    break;
                case Kind::Cons: program.emit_pattern_tag("cons", 2); break;
                default: throw ast_error("Unknown pattern kind");
            }
            program.emit_jump_if_zero(reject);

            if (pattern.kind == Kind::Char || pattern.kind == Kind::String || pattern.kind == Kind::Array) {
                program.emit_dup();
                if (pattern.kind == Kind::Char) program.emit_const(pattern.character);
                if (pattern.kind == Kind::String) program.emit_string(pattern.text);
                if (pattern.kind == Kind::Array) {
                    program.emit_length();
                    program.emit_const(static_cast<Integer>(pattern.children.size()));
                }
                program.emit_binop("==");
                program.emit_jump_if_zero(reject);
            }
            for (std::size_t i = 0; i < pattern.children.size(); ++i) {
                program.emit_dup();
                program.emit_const(static_cast<Integer>(i));
                if (pattern.kind == Kind::Cons || pattern.text == "cons") program.emit_field();
                else program.emit_elem();
                compile_pattern(program, pattern.children[i], reject);
            }
            program.emit_drop();
        }
        program.emit_jump(done);
        program.emit_label(reject);
        program.emit_drop();
        program.emit_jump(failure);
        program.emit_label(done);
    }

public:
    SwitchStmt(ExprNode value, std::vector<SwitchCase> cases)
        : value_(std::move(value)), cases_(std::move(cases)) {}

    void execute(Environment& env) const override {
        Value value = value_->evaluate(env);
        for (const auto& branch : cases_) {
            auto bindings = branch.pattern.match(value);
            if (!bindings) continue;
            ScopeGuard scope(env, env.current());
            for (auto& [name, bound] : *bindings) env.declare(name, std::move(bound));
            for (const auto& stmt : branch.body) stmt->execute(env);
            return;
        }
        throw interpret_error("No switch case matched", value_->position);
    }

    void compile(NSm::Program& program) const override {
        auto end = program.new_label();
        value_->compile(program);
        for (const auto& branch : cases_) {
            auto next = program.new_label();
            program.emit_enter();
            program.emit_dup();
            compile_pattern(program, branch.pattern, next);
            program.emit_drop();
            for (const auto& stmt : branch.body) stmt->compile(program);
            program.emit_leave();
            program.emit_jump(end);
            program.emit_label(next);
            program.emit_leave();
        }
        program.emit_drop();
        program.emit_match_fail(value_->position);
        program.emit_label(end);
    }
};

}

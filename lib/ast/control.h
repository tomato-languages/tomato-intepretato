#pragma once
#include "ast/ast.h"
#include "sm/compiler/pattern.h"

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
            NSm::CompilePattern(program, branch.pattern, next);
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

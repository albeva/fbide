//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "script/Ast.hpp"
#include "script/Environment.hpp"

namespace fbide::script {

/**
 * Finds out what names stand for, and checks all types, before a script runs.
 *
 * Changes the tree so that the generator has nothing left to decide: names
 * become variables, fields, elements and calls, conversions become nodes, and
 * operators on literals are calculated.
 */
class Checker final {
public:
    NO_COPY_AND_MOVE(Checker)

    /// Check `program`, and add errors to `diagnostics`. The checked program
    /// refers to `environment`.
    Checker(Program& program, const Environment& environment, std::vector<Diagnostic>& diagnostics);

    void check();

private:
    /// Variable of the script. The slot belongs to its procedure.
    struct Variable {
        Type type;
        std::size_t slot = 0;
        bool isShared = false;
    };
    using Symbol = std::variant<Variable, Value, const Procedure*>;
    using Scope = std::unordered_map<std::string, Symbol>;

    /// A scope while it exists.
    class OpenScope;

    void error(ErrorCode code, Position position, std::string message);
    /// Report a name that nothing defines, unless a broken line has it.
    void unknownName(const std::string& name, Position position, std::string message);

    // Declarations of the main program, known in the whole script
    void declareConstants(ConstStatement& statement);
    void declareType(TypeStatement& statement, Position position);
    void declareProcedure(Procedure& procedure);
    void checkProcedure(Procedure& procedure);

    // Names
    /// Add a name to the innermost scope.
    void declare(const std::string& name, Symbol symbol, Position position);
    [[nodiscard]] auto declareVariable(const std::string& name, const Type& type, Position position, bool isShared = false) -> std::size_t;
    [[nodiscard]] auto addSlot(const Type& type) -> std::size_t;
    [[nodiscard]] auto findSymbol(const std::string& name) const -> const Symbol*;
    [[nodiscard]] auto resolve(const TypeName& name) -> Type;

    // Statements
    void checkStatements(Block& block);
    /// The same in a scope of its own.
    void checkBlock(Block& block);
    void check(DimStatement& statement);
    void checkVariable(VariableDeclaration& variable, bool isShared);
    void check(ConstStatement& statement);
    void check(TypeStatement& statement);
    void check(AssignStatement& statement);
    void check(CallStatement& statement);
    void check(IfStatement& statement);
    void check(SelectStatement& statement);
    void check(ForStatement& statement);
    void check(LoopStatement& statement);
    void check(JumpStatement& statement);
    void check(ReturnStatement& statement);
    void check(PrintStatement& statement);
    void check(FileStatement& statement);
    void check(ReDimStatement& statement);
    void check(EraseStatement& statement);
    void check(EndStatement& statement);
    void check(ProcedureStatement& statement);

    /// Check the body of a loop.
    void checkLoopBody(Block& body, JumpTarget target);
    void checkBounds(Bounds& bounds);
    /// Check an array that a statement changes. Returns its type, or an invalid one.
    auto checkArrayVariable(ExpressionPtr& expression) -> Type;

    // Expressions. Each returns the type, which is also stored in the node.
    auto check(ExpressionPtr& expression) -> Type;
    auto checkNode(Expression& expression, LiteralExpression& node) -> Type;
    auto checkNode(Expression& expression, NameExpression& node) -> Type;
    auto checkNode(Expression& expression, MemberExpression& node) -> Type;
    auto checkNode(Expression& expression, UnaryExpression& node) -> Type;
    auto checkNode(Expression& expression, BinaryExpression& node) -> Type;
    auto checkNode(Expression& expression, IIfExpression& node) -> Type;
    auto checkNode(Expression& expression, BoundExpression& node) -> Type;
    template<typename Node>
    auto checkNode(Expression& expression, Node& node) -> Type;

    using Arguments = std::optional<std::vector<ExpressionPtr>>;
    /// Use `arguments` as the index of `expression`, if there are any.
    auto applyIndex(Expression& expression, const std::string& name, Arguments arguments) -> Type;
    auto checkHostName(Expression& expression, const std::string& name, Arguments arguments) -> Type;
    auto checkCall(Expression& expression, const Procedure& procedure, Arguments arguments) -> Type;
    auto checkHostCall(Expression& expression, const std::string& name, const std::vector<HostFunction>& overloads, Arguments arguments) -> Type;
    /// Call of a statement that the host provides, such as `Open`.
    auto checkStatementCall(Expression& expression, const std::string& name, Arguments arguments) -> Type;
    void checkAll(Arguments& arguments);
    /// Fit arguments, which are already checked, to the parameters.
    void fitArguments(const std::string& name, const Signature& signature, std::vector<ExpressionPtr>& arguments, Position position);

    /// Check a value or an array, but not the "result" of a `Sub`.
    auto checkOperand(ExpressionPtr& expression) -> Type;
    /// The same without arrays.
    auto checkValue(ExpressionPtr& expression) -> Type;
    /// Check a value, and convert it to `target`. `where` starts the message.
    void checkAs(ExpressionPtr& expression, const Type& target, std::string_view where);
    void checkCondition(ExpressionPtr& expression);
    void wrongOperands(BinaryOperator op, Position position, const Type& left, const Type& right);
    /// Convert a checked expression, or report that it has the wrong type.
    void convertTo(ExpressionPtr& expression, const Type& target, std::string_view where);
    /// Convert a checked simple expression, which is always possible.
    void convertTo(ExpressionPtr& expression, BaseType target);
    /// Replace the node by the result of calculating it.
    auto replace(Expression& expression, std::expected<Value, ErrorCode> value) -> Type;
    /// Value of a checked expression that has to be constant.
    [[nodiscard]] auto constantOf(const ExpressionPtr& expression, std::string_view where) -> std::optional<Value>;

    /// How messages call an unchecked expression.
    [[nodiscard]] static auto nameOf(const Expression& expression) -> std::string;

    Program& m_program;
    const Environment& m_environment;
    std::vector<Diagnostic>& m_diagnostics;

    std::unordered_map<std::string, const RecordType*> m_types;
    Procedure* m_procedure;            ///< Being checked.
    Position m_position;               ///< Of the statement being checked.
    std::vector<Scope> m_scopes;       ///< Of `m_procedure`, the innermost last.
    Scope m_module;                    ///< Names of the main program outside of blocks.
    std::vector<JumpTarget> m_targets; ///< Loops and `Select` around the statement.
};

} // namespace fbide::script

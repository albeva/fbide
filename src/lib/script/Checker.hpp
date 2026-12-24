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
#include "script/Names.hpp"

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
    void error(ErrorCode code, Position position, std::string message);
    /// Report a name that nothing defines, unless a broken line has it.
    void unknownName(std::string_view path, Position position, std::string message);
    /// Whether a name stands for one thing. Otherwise reports it, with `message`
    /// when nothing has this name.
    [[nodiscard]] auto isFound(const Names::Meaning& meaning, const std::string& name, Position position, std::string message) -> bool;

    // Declarations outside of procedures and blocks, known in the whole script
    void declareNamespaces(const Block& block);
    /// Call `visit` with each statement that it accepts, also in namespaces,
    /// where names mean what they mean at that line.
    template<typename Visit>
    void forEach(Block& block, const Visit& visit);
    void declareConstants(ConstStatement& statement);
    void declareEnum(EnumStatement& statement, Position position);
    void declareType(TypeStatement& statement, Position position);
    void declareProcedure(Procedure& procedure);
    /// Compare a procedure with the one that the host calls, if it has this name.
    void checkEntryPoint(Procedure& procedure);
    void checkProcedure(Procedure& procedure);

    // Names
    /// Add a name to the innermost scope.
    void declare(const std::string& name, Names::Symbol symbol, Position position);
    [[nodiscard]] auto declareVariable(const std::string& name, const Type& type, Position position, bool isShared = false) -> std::size_t;
    [[nodiscard]] auto addSlot(const Type& type) -> std::size_t;
    [[nodiscard]] auto resolve(const TypeName& name) -> Type;
    /// An array or dictionary with this type inside.
    [[nodiscard]] auto nest(const Type& type, Container container, Position position) -> Type;
    /// The container for what is in parentheses after the name of a type or
    /// parameter. `None` after an error.
    [[nodiscard]] auto containerOf(const TypeName& key) -> Container;
    /// The same after the name of a variable or field. The name of a type there
    /// is moved to `key`.
    [[nodiscard]] auto containerOf(Bounds& bounds) -> Container;

    // Statements
    void checkStatements(Block& block);
    /// The same in a scope of its own.
    void checkBlock(Block& block);
    void check(DimStatement& statement);
    void checkVariable(VariableDeclaration& variable, bool isShared);
    /// Check the bounds and the first values of a variable whose type is known.
    void checkStart(VariableDeclaration& variable);
    /// Check that a variable of a namespace starts with values that are known.
    void checkConstant(const VariableDeclaration& variable);
    void check(ConstStatement& statement);
    void check(TypeStatement& statement);
    void check(EnumStatement& statement);
    void check(AssignStatement& statement);
    /// Check an assignment to `Mid(...)`, if it is one. The target becomes a call.
    [[nodiscard]] auto checkMidStatement(AssignStatement& statement) -> bool;
    void check(CallStatement& statement);
    void check(IfStatement& statement);
    void check(SelectStatement& statement);
    /// Check the values of `Select Case As Const`.
    void checkConstantCases(SelectStatement& statement);
    void check(ForStatement& statement);
    void check(LoopStatement& statement);
    void check(JumpStatement& statement);
    void check(LabelStatement& statement);
    void check(GotoStatement& statement);
    void check(OnErrorStatement& statement);
    void check(ReturnStatement& statement);
    void check(PrintStatement& statement);
    void check(FileStatement& statement);
    void check(ReDimStatement& statement);
    void check(EraseStatement& statement);
    void check(SwapStatement& statement);
    void check(EndStatement& statement);
    void check(ProcedureStatement& statement);
    void check(NamespaceStatement& statement);
    void check(UsingStatement& statement);

    /// Note a variable, or with an empty name a `For`, that starts here.
    void addBarrier(const std::string& name, const Type& type);
    /// Check the jumps of a procedure when all its labels are known.
    void checkGotos();
    /// Check the body of a loop.
    void checkLoopBody(Block& body, JumpTarget target);
    void checkBounds(Bounds& bounds);
    /// Check an array, or also a dictionary, that a statement changes. Returns its
    /// type, or an invalid one.
    auto checkArrayVariable(ExpressionPtr& expression, bool isDictionaryPossible) -> Type;

    // Expressions. Each returns the type, which is also stored in the node.
    auto check(ExpressionPtr& expression) -> Type;
    auto checkNode(Expression& expression, LiteralExpression& node) -> Type;
    auto checkNode(Expression& expression, NameExpression& node) -> Type;
    auto checkNode(Expression& expression, MemberExpression& node) -> Type;
    auto checkNode(Expression& expression, IndexExpression& node) -> Type;
    auto checkNode(Expression& expression, UnaryExpression& node) -> Type;
    auto checkNode(Expression& expression, BinaryExpression& node) -> Type;
    auto checkNode(Expression& expression, IIfExpression& node) -> Type;
    auto checkNode(Expression& expression, BoundExpression& node) -> Type;
    template<typename Node>
    auto checkNode(Expression& expression, Node& node) -> Type;

    using Arguments = std::optional<std::vector<ExpressionPtr>>;
    /// Use `arguments` as the index of `expression`, if there are any. Messages
    /// call it `text`.
    auto applyIndex(Expression& expression, const std::string& text, Arguments arguments) -> Type;
    /// Use the name of `expression` for what it stands for.
    auto checkName(Expression& expression, const std::string& name, const Names::Meaning& meaning, Arguments arguments) -> Type;
    auto checkSymbol(Expression& expression, const std::string& name, const Names::Symbol& symbol, Arguments arguments) -> Type;
    auto checkHostName(Expression& expression, const std::string& name, const Environment::Entry& entry, Arguments arguments) -> Type;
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
    /// Check an expression, and convert it to `target`. `where` starts the message.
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

    /// Something that a jump can't enter, or not always.
    struct Barrier {
        std::size_t outer = 0; ///< The one around or before it.
        std::string name = {}; ///< Of a variable. Empty for a `For`.
        Type type = {};
    };
    struct Goto {
        Position position;
        std::string label;
        std::size_t barrier; ///< The last one before the statement.
        bool isHandler;      ///< Of `On Error`.
    };
    /// Labels and jumps of a procedure.
    struct Gotos {
        std::vector<Barrier> barriers { Barrier {} };        ///< The first stands for none.
        std::size_t barrier = 0;                             ///< The last one before the current statement.
        std::unordered_map<std::string, std::size_t> labels; ///< In lower case, with the last barrier before them.
        std::vector<Goto> gotos;
    };

    Program& m_program;
    const Environment& m_environment;
    std::vector<Diagnostic>& m_diagnostics;

    Names m_names;
    Procedure* m_procedure;            ///< Being checked.
    Position m_position;               ///< Of the statement being checked.
    std::vector<JumpTarget> m_targets; ///< Loops and `Select` around the statement.
    std::size_t m_calculatedText = 0;  ///< Bytes of all texts that `replace` made.
    Gotos m_gotos;                     ///< Of `m_procedure`.
};

} // namespace fbide::script

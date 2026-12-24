//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "script/Ast.hpp"
#include "script/Bytecode.hpp"

namespace fbide::script {

/// Translates a program that the checker found correct to bytecode.
class Generator final {
public:
    NO_COPY_AND_MOVE(Generator)

    /// Takes the record types out of `program`.
    explicit Generator(Program& program);

    [[nodiscard]] auto generate() -> Bytecode;

private:
    /// Where a variable of the current procedure is.
    struct Location {
        bool isReference; ///< A parameter by reference.
        std::uint32_t index;
    };
    /// Jumps out of a loop or `Select`, whose target isn't known yet.
    struct Exits {
        JumpTarget target;
        std::vector<std::size_t> exits = {};
        std::vector<std::size_t> continues = {};
    };

    /// Way to a part of a variable, whose indexes are on the stack.
    struct Path {
        std::size_t indexes = 0;
        std::size_t slot = 0; ///< For the start, when that isn't a variable.
    };

    [[nodiscard]] auto generate(const Procedure& procedure) -> CompiledProcedure;

    // Instructions
    auto emit(Opcode opcode, Position position, std::size_t a = 0, std::size_t b = 0) -> std::size_t;
    void emitConstant(Value value, Position position);
    void emitConvert(BaseType from, BaseType to, Position position);
    /// Calculate with the last two values, which have the type `operand`.
    void emitBinary(BinaryOperator op, BaseType operand, Position position);
    [[nodiscard]] auto here() const -> std::size_t { return m_code.instructions.size(); }
    /// Let a jump that was emitted go to the next instruction.
    void land(std::size_t jump);
    void land(const std::vector<std::size_t>& jumps);
    [[nodiscard]] auto addSlots(std::size_t count) -> std::size_t;
    [[nodiscard]] auto addType(const Type& type) -> std::size_t;
    /// Place of a function or variable of the host in `list`, which gets it when it is new.
    template<typename T>
    [[nodiscard]] auto addHostName(std::vector<const T*>& list, const T* item) -> std::size_t;

    // Statements
    void generate(const Block& block);
    /// Give the variables of all namespaces in `block` their first values.
    void generateNamespaces(const Block& block);
    void generate(const DimStatement& statement);
    void generate(const AssignStatement& statement);
    /// `+=` and similar.
    void generateChange(const AssignStatement& statement);
    void generate(const CallStatement& statement);
    void generate(const IfStatement& statement);
    void generate(const SelectStatement& statement);
    void generate(const ForStatement& statement);
    void generate(const LoopStatement& statement);
    void generate(const JumpStatement& statement);
    void generate(const LabelStatement& statement);
    void generate(const GotoStatement& statement);
    void generate(const OnErrorStatement& statement);
    /// Let an instruction get the place of a label when it is known.
    void addLabelUse(std::size_t instruction, const std::string& label);
    void generate(const ReturnStatement& statement);
    void generate(const PrintStatement& statement);
    void generate(const FileStatement& statement);
    void generate(const ReDimStatement& statement);
    void generate(const EraseStatement& statement);
    void generate(const SwapStatement& statement);
    void generate(const EndStatement& statement);
    // The checker or `generate()` has done everything for these.
    void generate(const ConstStatement& /* statement */) {}
    void generate(const TypeStatement& /* statement */) {}
    void generate(const EnumStatement& /* statement */) {}
    void generate(const ProcedureStatement& /* statement */) {}
    void generate(const NamespaceStatement& /* statement */) {}
    void generate(const UsingStatement& /* statement */) {}
    void generateArray(const VariableDeclaration& variable);
    /// Body of a loop. Gives the jumps out of it.
    [[nodiscard]] auto generateLoop(const Block& body, JumpTarget target) -> Exits;

    // Expressions, which put their value on the stack
    void generate(const Expression& expression);
    void generate(const Expression& expression, const LiteralExpression& node);
    void generate(const Expression& /* expression */, const NameExpression& /* node */) {} // Replaced by the checker.
    void generate(const Expression& /* expression */, const MemberExpression& /* node */) {}
    void generate(const Expression& /* expression */, const IndexExpression& /* node */) {}
    void generate(const Expression& expression, const UnaryExpression& node);
    void generate(const Expression& expression, const BinaryExpression& node);
    void generate(const Expression& expression, const IIfExpression& node);
    void generate(const Expression& expression, const BoundExpression& node);
    void generate(const Expression& expression, const ConvertExpression& node);
    void generate(const Expression& expression, const VariableExpression& node);
    void generate(const Expression& expression, const ElementExpression& node);
    void generate(const Expression& expression, const FieldExpression& /* node */) { generatePart(expression); }
    void generatePart(const Expression& expression);
    void generate(const Expression& expression, const CallExpression& node);
    void generate(const Expression& expression, const HostCallExpression& node);
    void generate(const Expression& expression, const HostVariableExpression& node);
    /// The value of `expression`, or `missing` when there is none.
    void generateOr(const ExpressionPtr& expression, Value missing, Position position);
    void generateHostCall(const Expression& expression, const HostCallExpression& node, bool ignoresResult);
    /// Jump when a condition is `when`. Leaves out what doesn't matter any more,
    /// so there can be several jumps.
    [[nodiscard]] auto branch(const Expression& condition, bool when) -> std::vector<std::size_t>;
    /// Whether it doesn't matter if this is calculated earlier or later.
    [[nodiscard]] static auto isPure(const Expression& expression) -> bool;

    // Places
    /// Put the indexes on the stack.
    [[nodiscard]] auto generatePath(const Expression& expression) -> Path;
    /// Go to the place. `above` other values are on the stack after the indexes.
    void go(const Expression& expression, const Path& path, bool isChange, std::size_t above = 0);
    /// The variable when an expression is an element of one that is an array.
    [[nodiscard]] auto asArraySlot(const Expression& expression) const -> const VariableExpression*;

    // Variables and references
    [[nodiscard]] auto locate(const VariableExpression& variable) const -> Location;
    /// The slot for an expression that is a variable without further steps.
    [[nodiscard]] auto asSlot(const Expression& expression) const -> const VariableExpression*;
    /// Make a reference to a variable or a part of it. Any other value gets a
    /// variable of its own first.
    void refer(const Expression& expression);
    /// Make a reference for an argument, and check that what it refers to exists.
    void referArgument(const Expression& argument);
    /// Take a value from the stack into a variable or a part of it.
    void store(const Expression& target);

    Program& m_program;
    Bytecode m_bytecode;
    std::unordered_map<const Procedure*, std::size_t> m_procedures;
    // What the bytecode has so far, and where.
    std::unordered_map<const void*, std::size_t> m_hostNames;
    std::unordered_map<std::string, std::size_t> m_constants; ///< By their bytes, which also tell 0 from -0.

    // The current procedure
    CompiledProcedure m_code;
    std::vector<Location> m_locations; ///< For each slot of the checker.
    std::vector<Exits> m_exits;
    std::size_t m_start = 0;                               ///< First instruction of the current statement.
    std::unordered_map<std::string, std::size_t> m_labels; ///< In lower case.
    std::vector<std::pair<std::size_t, std::string>> m_labelUses;
    Position m_position; ///< Of the current statement.
    bool m_isMain = true;
};

} // namespace fbide::script

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "script/Operators.hpp"
#include "script/Signature.hpp"

/**
 * The tree of a script.
 *
 * The parser makes it without knowing what a name stands for: `a(1)` can be an
 * element or a call. The checker replaces such nodes (`NameExpression`,
 * `MemberExpression`) with precise ones and stores types and slots, so the
 * generator doesn't look anything up.
 */
namespace fbide::script {

struct Expression;
struct Statement;
struct Procedure;
struct HostFunction;
struct HostVariable;

using ExpressionPtr = std::unique_ptr<Expression>;
using StatementPtr = std::unique_ptr<Statement>;
using Block = std::vector<StatementPtr>;

// ---------------------------------------------------------------------------
// Expressions
// ---------------------------------------------------------------------------

struct LiteralExpression {
    Value value;
};

/// `name` or `name(arguments)`. Replaced by the checker.
struct NameExpression {
    std::string name; ///< With a dot in front for `..name`, see `Names`.
    std::optional<std::vector<ExpressionPtr>> arguments;
    bool isStatement = false; ///< A statement such as `Open`, see `Environment::statement`.
};

/// `base.name` or `base.name(arguments)`. Replaced by the checker.
struct MemberExpression {
    ExpressionPtr base;
    Position position; ///< Of `name`.
    std::string name;
    std::optional<std::vector<ExpressionPtr>> arguments;
};

/// `base(arguments)`, where `base` has arguments itself, as in `list(1)(2)`.
/// Replaced by the checker.
struct IndexExpression {
    ExpressionPtr base;
    std::vector<ExpressionPtr> arguments;
};

struct UnaryExpression {
    UnaryOperator op;
    ExpressionPtr operand;
};

struct BinaryExpression {
    BinaryOperator op;
    ExpressionPtr left;
    ExpressionPtr right;
};

struct IIfExpression {
    ExpressionPtr condition;
    ExpressionPtr whenTrue;
    ExpressionPtr whenFalse;
};

/// `LBound` or `UBound`.
struct BoundExpression {
    bool isUpper;
    ExpressionPtr array;
};

/// Conversion to the type of the expression. Made by the checker, as are all
/// that follow.
struct ConvertExpression {
    ExpressionPtr operand;
};

struct VariableExpression {
    std::size_t slot;
    bool isShared; ///< In the main program instead of the current procedure.
};

struct ElementExpression {
    ExpressionPtr array;
    ExpressionPtr index;
};

struct FieldExpression {
    ExpressionPtr record;
    std::size_t field;
};

struct CallExpression {
    const Procedure* procedure;
    std::vector<ExpressionPtr> arguments; ///< One for each parameter.
};

struct HostCallExpression {
    const HostFunction* function;
    std::vector<ExpressionPtr> arguments; ///< One for each parameter.
};

struct HostVariableExpression {
    const HostVariable* variable;
};

struct Expression {
    using Node = std::variant<
        LiteralExpression, NameExpression, MemberExpression, IndexExpression, UnaryExpression, BinaryExpression, IIfExpression, BoundExpression,
        ConvertExpression, VariableExpression, ElementExpression, FieldExpression, CallExpression, HostCallExpression, HostVariableExpression
    >;

    Position position;
    Node node;
    Type type = {};
    int depth = 1;      ///< Levels of expressions in it. Limited, as they are walked recursively.
    bool isAny = false; ///< An argument after `Any`, as in `Trim(text, Any " ")`.

    template<typename T>
    [[nodiscard]] auto as() -> T* { return std::get_if<T>(&node); }
    template<typename T>
    [[nodiscard]] auto as() const -> const T* { return std::get_if<T>(&node); }

    /// Whether a checked expression is a variable of the script, or a part of one.
    [[nodiscard]] auto isVariable() const -> bool;
};

// ---------------------------------------------------------------------------
// Statements
// ---------------------------------------------------------------------------

/// A type as written: `Integer`, or the name of a record or an enumeration.
struct TypeName {
    Position position;
    BaseType base = BaseType::Invalid;
    std::string record {}; ///< Can have a namespace in front, see `Names`.
    /// What follows it in parentheses, the outermost first: the type of the
    /// keys, or `BaseType::None` for an array.
    std::vector<TypeName> containers {};
};

/// Bounds of an array as written. Both are empty for `()`.
struct Bounds {
    std::optional<TypeName> key {}; ///< For a dictionary, such as `(String)`.
    ExpressionPtr lower {};         ///< Missing means 0.
    ExpressionPtr upper {};
    bool fromList = false; ///< `(...)`
};

/// One variable of `Dim` or `Var`.
struct VariableDeclaration {
    Position position;
    std::string name;
    std::optional<TypeName> typeName {}; ///< Missing for `Var`.
    std::optional<Bounds> bounds {};     ///< Set for arrays.
    ExpressionPtr value {};
    std::optional<std::vector<ExpressionPtr>> list {}; ///< `{1, 2, 3}`
    // Set by the checker.
    Type type = {};
    std::size_t slot = 0;
};

struct DimStatement {
    bool isShared = false;
    std::vector<VariableDeclaration> variables {};
};

struct ConstantDeclaration {
    Position position;
    std::string name;
    std::optional<TypeName> typeName {};
    ExpressionPtr value {};
};

struct ConstStatement {
    std::vector<ConstantDeclaration> constants {};
};

struct FieldDeclaration {
    Position position;
    std::string name;
    TypeName typeName {};
    std::optional<Bounds> bounds {};
};

struct TypeStatement {
    std::string name;
    std::vector<FieldDeclaration> fields {};
};

struct EnumStatement {
    struct Member {
        Position position;
        std::string name;
        ExpressionPtr value {}; ///< Can be missing.
    };
    std::string name {}; ///< Can be empty.
    bool isExplicit = false;
    std::vector<Member> members {};
};

/// `target = value`, or `target op= value`. For `Mid(...) = value`, the checker
/// makes a call with all of it in `target`.
struct AssignStatement {
    ExpressionPtr target {};
    std::optional<BinaryOperator> op {};
    ExpressionPtr value {};
    BaseType operand = BaseType::Invalid; ///< For `op`: both sides are converted to it. Set by the checker.
};

struct CallStatement {
    ExpressionPtr call {};
};

/// `name:` at the start of a line. A label, or the call of a procedure.
struct LabelStatement {
    std::string name;
    CallStatement call {};
    bool isLabel = false; ///< Set by the checker.
};

struct GotoStatement {
    Position position; ///< Of `label`.
    std::string label;
};

/// `On Error Goto label`, or `Goto 0` without a label.
struct OnErrorStatement {
    Position position; ///< Of `label`.
    std::string label {};
    bool isLocal = false;
};

struct IfStatement {
    struct Branch {
        ExpressionPtr condition {};
        Block body {};
    };
    std::vector<Branch> branches {};
    Block otherwise {};
};

struct SelectStatement {
    /// `value`, `value To upper`, or `Is op value`.
    struct Test {
        BinaryOperator op = BinaryOperator::Equal;
        ExpressionPtr value {};
        ExpressionPtr upper {};
    };
    struct Case {
        std::vector<Test> tests {};
        Block body {};
        std::vector<ExpressionPtr> conditions {}; ///< The tests as conditions. Set by the checker.
    };
    bool isConst = false; ///< `As Const`
    ExpressionPtr value {};
    std::vector<Case> cases {};
    Block otherwise {};
    std::size_t slot = 0; ///< Holds the value. Set by the checker.
};

struct ForStatement {
    Position position;
    std::string name;                    ///< Can have a namespace in front, when it isn't declared here.
    std::optional<TypeName> typeName {}; ///< Declares the variable when set.
    ExpressionPtr start {};
    ExpressionPtr limit {};
    ExpressionPtr step {}; ///< Can be missing.
    Block body {};
    ExpressionPtr variable {}; ///< Set by the checker.
};

/// `While ... Wend` and `Do ... Loop`.
struct LoopStatement {
    struct Condition {
        ExpressionPtr expression {};
        bool isUntil = false;
    };
    bool isWhile = false;
    std::optional<Condition> before {};
    std::optional<Condition> after {};
    Block body {};
};

enum class JumpTarget : std::uint8_t {
    For,
    While,
    Do,
    Select,
};

/// `Exit` or `Continue` of a loop or `Select`.
struct JumpStatement {
    bool isContinue = false;
    JumpTarget target = JumpTarget::For;
};

/// `Return`, `Exit Sub`, `Exit Function` and `Function = value`.
struct ReturnStatement {
    enum class Form : std::uint8_t {
        Return,
        ExitSub,
        ExitFunction,
        SetResult, ///< Continues with the next statement.
    };
    Form form = Form::Return;
    ExpressionPtr value {};
};

/// `Print` or `Write` to the output of the script.
struct PrintStatement {
    enum class Separator : std::uint8_t {
        None,
        Semicolon,
        Comma,
    };
    struct Item {
        ExpressionPtr value {}; ///< Can be missing, as in `Print , 1`.
        Separator separator = Separator::None;
    };
    bool isWrite = false;
    std::vector<Item> items {};
};

/// Statement about files, such as `Input #1, a, b`. Each part of it is a call.
struct FileStatement {
    ExpressionPtr number {};             ///< Evaluated once. Missing when the calls have all their arguments.
    std::vector<ExpressionPtr> calls {}; ///< The checker adds the number in front of the arguments.
    std::size_t slot = 0;                ///< Holds the number. Set by the checker.
};

struct ReDimStatement {
    struct Item {
        ExpressionPtr array {};
        Bounds bounds {};
        std::optional<TypeName> typeName {};
    };
    bool isPreserve = false;
    std::vector<Item> items {};
};

/// Empties arrays and dictionaries, or removes entries from these.
struct EraseStatement {
    std::vector<ExpressionPtr> arrays {};
};

struct SwapStatement {
    ExpressionPtr left {};
    ExpressionPtr right {};
};

struct EndStatement {
    ExpressionPtr code {};
};

/// Place of a procedure in the main program.
struct ProcedureStatement {
    Procedure* procedure;
};

/// `Namespace path ... End Namespace`, with declarations only.
struct NamespaceStatement {
    std::string path {}; ///< One name, or several with dots.
    Block body {};
};

struct UsingStatement {
    struct Item {
        Position position;
        std::string path {};
    };
    std::vector<Item> items {};
};

struct Statement {
    using Node = std::variant<
        DimStatement, ConstStatement, TypeStatement, EnumStatement, AssignStatement, CallStatement, IfStatement, SelectStatement,
        ForStatement, LoopStatement, JumpStatement, LabelStatement, GotoStatement, OnErrorStatement, ReturnStatement, PrintStatement,
        FileStatement, ReDimStatement, EraseStatement, SwapStatement, EndStatement, ProcedureStatement, NamespaceStatement, UsingStatement
    >;

    Position position;
    Node node;
};

// ---------------------------------------------------------------------------
// Procedures and the whole script
// ---------------------------------------------------------------------------

struct ParameterDeclaration {
    Position position;
    std::string name;
    TypeName typeName {};
    std::optional<TypeName> container {}; ///< In parentheses after the name, see `TypeName::containers`.
    std::optional<bool> isByRef {};       ///< Missing: depends on the type.
    ExpressionPtr defaultValue {};
};

struct Procedure {
    Position position;
    std::string name; ///< Empty for the main program.
    bool isFunction = false;
    bool hasSignature = true; ///< False when its first line couldn't be read.
    std::vector<ParameterDeclaration> parameters {};
    TypeName resultName {};
    Block body {};
    std::unordered_set<std::string> targets {}; ///< Where `Goto` and `On Error` jump to, in lower case.
    // Set by the checker.
    Signature signature;
    std::string entryPoint {};  ///< Its name for the host, in lower case, when the host calls it.
    std::vector<Type> slots {}; ///< Variables: first the parameters, then for a function the result, then the others.
};

struct Program {
    Procedure main;
    std::vector<std::unique_ptr<Procedure>> procedures {};
    std::vector<std::unique_ptr<RecordType>> types {}; ///< Set by the checker.
    /// All names that can be labels, in lower case.
    std::unordered_set<std::string> labels;
    /// Names in lines that couldn't be read. They may have been declared there.
    std::unordered_set<std::string> namesInBrokenLines;
};

// Checking and translating go through the tree with recursion. These limits
// are for a stack of 256 KB: threads can have much less than the main one.

/// Most blocks, calls, parentheses and similar inside each other.
inline constexpr int kMaxNesting = 100;
/// Most levels of an expression. It has more than what is nested: each operator in `a + b + c` adds one.
inline constexpr int kMaxDepth = 200;

} // namespace fbide::script

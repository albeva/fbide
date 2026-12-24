//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "script/Ast.hpp"
#include "script/Token.hpp"

namespace fbide::script {

/**
 * Turns tokens into the tree of a script.
 *
 * After an error it continues with the next line, so several errors are found
 * in one go. A line with an error can be missing in the tree.
 */
class Parser final {
public:
    NO_COPY_AND_MOVE(Parser)

    /// Parse the result of `Lexer::tokenize`, and add errors to `diagnostics`.
    Parser(std::vector<Token> tokens, std::vector<Diagnostic>& diagnostics);

    [[nodiscard]] auto parse() -> Program;

private:
    /// Thrown after an error was added. Caught by the statement, or by the head
    /// of the block around it, and never leaves this class.
    struct Abandoned {};

    enum class BlockKind : std::uint8_t {
        If,
        Select,
        For,
        While,
        Do,
        Sub,
        Function,
        Type,
        Enum,
        Namespace,
    };
    struct BlockInfo;
    [[nodiscard]] static auto blocks() -> std::span<const BlockInfo>;

    /// Counts nested blocks and expressions while it exists.
    class Nesting;
    /// An open block while it exists.
    class OpenBlock;

    // Tokens
    [[nodiscard]] auto peek(std::size_t offset = 0) const -> const Token&;
    [[nodiscard]] auto at(const TokenKind kind) const -> bool { return peek().kind == kind; }
    /// At a name or reserved word, ignoring case. `word` is in lower case.
    [[nodiscard]] auto atWord(std::string_view word) const -> bool;
    [[nodiscard]] auto atStatementEnd() const -> bool;
    [[nodiscard]] auto atProcedure() const -> bool;
    /// At `name` or `..name`.
    [[nodiscard]] auto atReference() const -> bool { return at(TokenKind::Name) || at(TokenKind::Dot); }
    auto advance() -> const Token&;
    auto accept(TokenKind kind) -> bool;
    void expect(TokenKind kind, std::string_view expected);
    [[nodiscard]] auto expectName(std::string_view expected) -> std::string;
    /// Name that a statement declares. It can't have a namespace in front.
    [[nodiscard]] auto expectNewName(std::string_view expected) -> std::string;
    /// Name, or `..name` for one outside of all namespaces, which gives `.name`.
    [[nodiscard]] auto expectFirstName(std::string_view expected) -> std::string;
    /// Name after a dot, which can be any word.
    [[nodiscard]] auto expectMemberName() -> const Token&;
    /// Add the names after dots to `path`, such as `B` and `C` in `A.B.C`.
    [[nodiscard]] auto parsePath(std::string path) -> std::string;

    // Errors
    void error(ErrorCode code, Position position, std::string message);
    [[noreturn]] void fail(ErrorCode code, Position position, std::string message);
    /// Fail at the current token, where `expected` should have been.
    [[noreturn]] void failExpected(std::string_view expected);
    /// Go to the end of the line, and remember all names in it.
    void skipLine();
    /// Report a statement that scripts don't have, and skip its block.
    [[noreturn]] void refuseStatement();

    // Blocks
    [[nodiscard]] auto parseBlock() -> Block;
    void parseStatementInto(Block& block);
    /// Kind of the block that the current token ends or divides.
    [[nodiscard]] auto findBlockEnd() const -> std::optional<BlockKind>;
    [[nodiscard]] auto isOpen(BlockKind kind) const -> bool;
    /// Inside of anything but namespaces.
    [[nodiscard]] auto isInBlock() const -> bool;
    /// Read the end of a block that started at `start`, or report that it is missing.
    auto expectBlockEnd(BlockKind kind, Position start) -> bool;
    /// Read the head of a block, and tell whether it had no error. After one,
    /// the body is still read.
    template<typename Read>
    auto readHead(const Read& read) -> bool;

    // Statements
    [[nodiscard]] auto parseStatement() -> Statement::Node;
    [[nodiscard]] auto parseDim() -> DimStatement;
    [[nodiscard]] auto parseVar() -> DimStatement;
    [[nodiscard]] auto parseConst() -> ConstStatement;
    [[nodiscard]] auto parseType() -> TypeStatement;
    void parseFields(TypeStatement& type);
    [[nodiscard]] auto parseEnum() -> EnumStatement;
    void parseMembers(EnumStatement& statement);
    [[nodiscard]] auto parseIf() -> IfStatement;
    void parseIfOnOneLine(IfStatement& statement);
    [[nodiscard]] auto parseSelect() -> SelectStatement;
    [[nodiscard]] auto parseCaseTests(bool isConst) -> std::vector<SelectStatement::Test>;
    [[nodiscard]] auto parseFor() -> ForStatement;
    [[nodiscard]] auto parseWhile() -> LoopStatement;
    [[nodiscard]] auto parseDo() -> LoopStatement;
    [[nodiscard]] auto parseLoopCondition() -> std::optional<LoopStatement::Condition>;
    void parseNext(const std::string& name, Position start);
    /// `Exit` or `Continue`.
    [[nodiscard]] auto parseJump() -> Statement::Node;
    [[nodiscard]] auto parseGoto() -> GotoStatement;
    [[nodiscard]] auto parseOnError() -> OnErrorStatement;
    /// Name of a label that something jumps to.
    [[nodiscard]] auto expectLabel() -> std::string;
    [[nodiscard]] auto parseReDim() -> ReDimStatement;
    [[nodiscard]] auto parseErase() -> EraseStatement;
    [[nodiscard]] auto parseSwap() -> SwapStatement;
    [[nodiscard]] auto parseAssignmentOrCall() -> Statement::Node;
    [[nodiscard]] auto parseProcedure() -> ProcedureStatement;
    [[nodiscard]] auto parseParameters() -> std::vector<ParameterDeclaration>;
    [[nodiscard]] auto parseNamespace() -> NamespaceStatement;
    [[nodiscard]] auto parseUsing() -> UsingStatement;

    // Output and files, in ParserFiles.cpp
    /// `Print` or `Write`, to the output or to a file.
    [[nodiscard]] auto parsePrint() -> Statement::Node;
    [[nodiscard]] auto parsePrintItems(bool isWrite) -> std::vector<PrintStatement::Item>;
    /// `Input` or `Line Input`.
    [[nodiscard]] auto parseInput() -> FileStatement;
    [[nodiscard]] auto parseClose() -> FileStatement;
    [[nodiscard]] auto parseSeek() -> CallStatement;
    /// `Err = number`
    [[nodiscard]] auto parseSetErr() -> CallStatement;
    // These are also functions, with parentheses around all arguments
    [[nodiscard]] auto parseOpen(bool isFunction) -> ExpressionPtr;
    [[nodiscard]] auto parseOpenMode() -> std::string;
    /// `Read`, `Write` or `Read Write` after `Access`, in lower case. Empty without `Access`.
    [[nodiscard]] auto parseAccess() -> std::string;
    /// `Get` or `Put`.
    [[nodiscard]] auto parseTransfer(bool isFunction) -> ExpressionPtr;
    [[nodiscard]] auto parseCloseFunction() -> ExpressionPtr;
    [[nodiscard]] auto parseInputFunction() -> ExpressionPtr;
    /// Number of a file, with or without `#`.
    [[nodiscard]] auto parseFileNumber() -> ExpressionPtr;
    /// Variable that a statement reads into.
    [[nodiscard]] auto parseTarget() -> ExpressionPtr;
    /// Call of a statement that the host provides, without the `arguments` that are nullptr.
    template<typename... Arguments>
    [[nodiscard]] auto makeStatement(Position position, std::string name, Arguments... arguments) -> ExpressionPtr;
    [[nodiscard]] auto makeText(Position position, std::string text) -> ExpressionPtr;

    // Parts of statements
    /// A type with all that is in parentheses after it.
    [[nodiscard]] auto parseTypeName() -> TypeName;
    [[nodiscard]] auto parseTypeWithoutContainers() -> TypeName;
    /// `()` or `(String)` after the name of a type or a parameter.
    [[nodiscard]] auto parseContainer() -> TypeName;
    /// The type after `As`, if there is one.
    [[nodiscard]] auto parseOptionalType() -> std::optional<TypeName>;
    [[nodiscard]] auto parseTypeAfterAs() -> TypeName;
    /// `(3)`, `(1 To 3)`, `()`, `(Any)`, `(...)` or `(String)`, if there is one.
    /// `(Name)` can be a bound or an enumeration, which the checker finds out.
    [[nodiscard]] auto parseBounds() -> std::optional<Bounds>;
    [[nodiscard]] auto parseList() -> std::vector<ExpressionPtr>;
    /// Arguments of a call, each of which can have `Any` in front.
    [[nodiscard]] auto parseArguments() -> std::vector<ExpressionPtr>;

    // Expressions
    [[nodiscard]] auto parseExpression(int level = 0) -> ExpressionPtr;
    [[nodiscard]] auto parseOperand() -> ExpressionPtr;
    /// Name with its members and arguments.
    [[nodiscard]] auto parseReference() -> ExpressionPtr;
    /// `Name arguments`, the call statement without parentheses.
    [[nodiscard]] auto parseCallWithoutParentheses() -> ExpressionPtr;
    /// The name after `base` and a dot.
    [[nodiscard]] auto parseMember(ExpressionPtr base) -> ExpressionPtr;
    void setArguments(Expression& call, std::vector<ExpressionPtr> arguments);
    [[nodiscard]] auto make(Position position, Expression::Node node, int childDepth = 0) -> ExpressionPtr;
    [[nodiscard]] static auto depthOf(const std::vector<ExpressionPtr>& list) -> int;
    void setDepth(Expression& expression, int childDepth);

    std::vector<Token> m_tokens;
    std::vector<Diagnostic>& m_diagnostics;
    Program m_program;
    std::vector<BlockKind> m_open;             ///< Open blocks, the innermost last.
    std::unordered_set<std::string> m_targets; ///< Labels that the current procedure jumps to.
    std::size_t m_index = 0;
    int m_nesting = 0;
    int m_brokenLine = 0;     ///< The last one that couldn't be read.
    bool m_isOneLine = false; ///< Inside an `If` on one line, where `Else` ends a statement.
};

} // namespace fbide::script

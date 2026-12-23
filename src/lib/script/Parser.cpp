//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Parser.hpp"
using namespace fbide::script;

// ---------------------------------------------------------------------------
// Tables
// ---------------------------------------------------------------------------

namespace {

/// How tight operators bind. See the table in the design; `Not` and the signs
/// are prefix operators between these.
constexpr int kNotLevel = 6;
constexpr int kSignLevel = 14;

struct BinaryToken {
    BinaryOperator op;
    int level;
};

auto findBinary(const TokenKind kind) -> std::optional<BinaryToken> {
    switch (kind) {
    case TokenKind::AndAlso:
        return BinaryToken { .op = BinaryOperator::AndAlso, .level = 1 };
    case TokenKind::OrElse:
        return BinaryToken { .op = BinaryOperator::OrElse, .level = 1 };
    case TokenKind::Xor:
        return BinaryToken { .op = BinaryOperator::Xor, .level = 2 };
    case TokenKind::Eqv:
        return BinaryToken { .op = BinaryOperator::Eqv, .level = 2 };
    case TokenKind::Imp:
        return BinaryToken { .op = BinaryOperator::Imp, .level = 2 };
    case TokenKind::Or:
        return BinaryToken { .op = BinaryOperator::Or, .level = 3 };
    case TokenKind::And:
        return BinaryToken { .op = BinaryOperator::And, .level = 4 };
    case TokenKind::Equal:
        return BinaryToken { .op = BinaryOperator::Equal, .level = 6 };
    case TokenKind::NotEqual:
        return BinaryToken { .op = BinaryOperator::NotEqual, .level = 6 };
    case TokenKind::Less:
        return BinaryToken { .op = BinaryOperator::Less, .level = 6 };
    case TokenKind::Greater:
        return BinaryToken { .op = BinaryOperator::Greater, .level = 6 };
    case TokenKind::LessEqual:
        return BinaryToken { .op = BinaryOperator::LessEqual, .level = 6 };
    case TokenKind::GreaterEqual:
        return BinaryToken { .op = BinaryOperator::GreaterEqual, .level = 6 };
    case TokenKind::Ampersand:
        return BinaryToken { .op = BinaryOperator::Concat, .level = 7 };
    case TokenKind::Plus:
        return BinaryToken { .op = BinaryOperator::Add, .level = 8 };
    case TokenKind::Minus:
        return BinaryToken { .op = BinaryOperator::Subtract, .level = 8 };
    case TokenKind::Shl:
        return BinaryToken { .op = BinaryOperator::ShiftLeft, .level = 9 };
    case TokenKind::Shr:
        return BinaryToken { .op = BinaryOperator::ShiftRight, .level = 9 };
    case TokenKind::Mod:
        return BinaryToken { .op = BinaryOperator::Modulo, .level = 10 };
    case TokenKind::Backslash:
        return BinaryToken { .op = BinaryOperator::IntegerDivide, .level = 11 };
    case TokenKind::Star:
        return BinaryToken { .op = BinaryOperator::Multiply, .level = 12 };
    case TokenKind::Slash:
        return BinaryToken { .op = BinaryOperator::Divide, .level = 12 };
    case TokenKind::Caret:
        return BinaryToken { .op = BinaryOperator::Power, .level = 14 };
    default:
        return std::nullopt;
    }
}

/// Operator of `+=` and similar.
auto findAssignment(const TokenKind kind) -> std::optional<BinaryOperator> {
    switch (kind) {
    case TokenKind::PlusAssign:
        return BinaryOperator::Add;
    case TokenKind::MinusAssign:
        return BinaryOperator::Subtract;
    case TokenKind::StarAssign:
        return BinaryOperator::Multiply;
    case TokenKind::SlashAssign:
        return BinaryOperator::Divide;
    case TokenKind::BackslashAssign:
        return BinaryOperator::IntegerDivide;
    case TokenKind::CaretAssign:
        return BinaryOperator::Power;
    case TokenKind::AmpersandAssign:
        return BinaryOperator::Concat;
    default:
        return std::nullopt;
    }
}

/// A name or a reserved word, as written.
auto isWord(const Token& token) -> bool {
    return token.kind != TokenKind::String && !token.text.empty();
}

auto refusal(const std::string_view word) -> std::string {
    return "Scripts don't support " + quote(word) + ": " + std::string { findReservedWord(word)->hint };
}

/// FreeBASIC blocks that scripts don't have. `End` and the same word end them.
constexpr std::array<std::string_view, 7> kRefusedBlocks { "asm", "class", "enum", "extern", "scope", "union", "with" };

} // namespace

// ---------------------------------------------------------------------------
// Tokens and errors
// ---------------------------------------------------------------------------

class Parser::Nesting final {
public:
    NO_COPY_AND_MOVE(Nesting)
    explicit Nesting(Parser& parser)
    : m_parser(parser) {
        if (parser.m_nesting >= kMaxDepth) {
            parser.fail(ErrorCode::NestedTooDeeply, parser.peek().position, "Blocks or expressions are nested too deeply");
        }
        parser.m_nesting++;
    }
    ~Nesting() { m_parser.m_nesting--; }

private:
    Parser& m_parser;
};

class Parser::OpenBlock final {
public:
    NO_COPY_AND_MOVE(OpenBlock)
    OpenBlock(Parser& parser, const BlockKind kind)
    : m_parser(parser) {
        parser.m_open.push_back(kind);
    }
    ~OpenBlock() { m_parser.m_open.pop_back(); }

private:
    Parser& m_parser;
};

Parser::Parser(std::vector<Token> tokens, std::vector<Diagnostic>& diagnostics)
: m_tokens(std::move(tokens))
, m_diagnostics(diagnostics) {}

auto Parser::peek(const std::size_t offset) const -> const Token& {
    return m_tokens[std::min(m_index + offset, m_tokens.size() - 1)];
}

auto Parser::atWord(const std::string_view word) const -> bool {
    return isWord(peek()) && toLower(peek().text) == word;
}

auto Parser::atStatementEnd() const -> bool {
    return at(TokenKind::EndOfLine) || at(TokenKind::Colon) || at(TokenKind::EndOfFile) || (m_isOneLine && at(TokenKind::Else));
}

auto Parser::atProcedure() const -> bool {
    return at(TokenKind::Sub) || (at(TokenKind::Function) && peek(1).kind != TokenKind::Equal);
}

auto Parser::advance() -> const Token& {
    const auto& token = peek();
    if (m_index + 1 < m_tokens.size()) {
        m_index++;
    }
    return token;
}

auto Parser::accept(const TokenKind kind) -> bool {
    if (!at(kind)) {
        return false;
    }
    advance();
    return true;
}

void Parser::expect(const TokenKind kind, const std::string_view expected) {
    if (!accept(kind)) {
        failExpected(expected);
    }
}

auto Parser::expectName(const std::string_view expected) -> std::string {
    if (!at(TokenKind::Name)) {
        if (isWord(peek())) {
            fail(ErrorCode::SyntaxError, peek().position, quote(peek().text) + " is a word of the language, use another name");
        }
        failExpected(expected);
    }
    return advance().text;
}

auto Parser::expectNewName(const std::string_view expected) -> std::string {
    auto name = expectName(expected);
    if (at(TokenKind::Dot)) {
        fail(ErrorCode::Unsupported, peek().position, "Names are declared inside of their namespace, between " + quote("Namespace " + name) + " and 'End Namespace'");
    }
    return name;
}

auto Parser::expectFirstName(const std::string_view expected) -> std::string {
    if (!accept(TokenKind::Dot)) {
        return expectName(expected);
    }
    accept(TokenKind::Dot); // `.name` means the same.
    return "." + expectName("a name after '.'");
}

auto Parser::parsePath(std::string path) -> std::string {
    while (accept(TokenKind::Dot)) {
        // The host can use any word.
        if (!isWord(peek())) {
            failExpected("a name after '.'");
        }
        path += "." + advance().text;
    }
    return path;
}

void Parser::error(const ErrorCode code, const Position position, std::string message) {
    m_diagnostics.push_back({ .code = code, .position = position, .message = std::move(message) });
}

void Parser::fail(const ErrorCode code, const Position position, std::string message) {
    error(code, position, std::move(message));
    throw Abandoned {};
}

void Parser::failExpected(const std::string_view expected) {
    const auto& token = peek();
    if (token.kind == TokenKind::Invalid) {
        throw Abandoned {}; // Reported by the lexer.
    }
    if (token.kind == TokenKind::Refused) {
        fail(ErrorCode::Unsupported, token.position, refusal(token.text));
    }
    auto message = "Expected " + std::string { expected };
    if (isWord(token)) {
        message += ", found " + quote(token.text);
    }
    fail(ErrorCode::SyntaxError, token.position, std::move(message));
}

void Parser::skipLine() {
    while (m_index > 0 && m_tokens[m_index - 1].kind != TokenKind::EndOfLine) {
        m_index--;
    }
    while (!at(TokenKind::EndOfLine) && !at(TokenKind::EndOfFile)) {
        if (const auto& token = advance(); isWord(token)) {
            m_program.namesInBrokenLines.insert(toLower(token.text));
        }
    }
}

void Parser::refuseStatement() {
    const auto word = toLower(peek().text);
    error(ErrorCode::Unsupported, peek().position, refusal(peek().text));

    if (std::ranges::find(kRefusedBlocks, word) != kRefusedBlocks.end()) {
        const auto isEnd = [&](const std::size_t index) {
            return m_tokens[index].kind == TokenKind::End && index + 1 < m_tokens.size() && toLower(m_tokens[index + 1].text) == word;
        };
        auto last = m_index;
        while (last < m_tokens.size() && !isEnd(last)) {
            last++;
        }
        while (last < m_tokens.size() && m_index < last) {
            skipLine();
            if (m_index < last) {
                advance();
            }
        }
    }
    throw Abandoned {};
}

// ---------------------------------------------------------------------------
// Blocks
// ---------------------------------------------------------------------------

auto Parser::parse() -> Program {
    while (!at(TokenKind::EndOfFile)) {
        std::ranges::move(parseBlock(), std::back_inserter(m_program.main.body));
    }
    return std::move(m_program);
}

auto Parser::parseBlock() -> Block {
    Block block;
    while (true) {
        while (accept(TokenKind::EndOfLine) || accept(TokenKind::Colon)) {}
        if (at(TokenKind::EndOfFile)) {
            return block;
        }
        if ((atProcedure() || at(TokenKind::Namespace)) && isInBlock()) {
            return block; // The end of the current block is missing.
        }
        if (const auto end = findBlockEnd()) {
            if (isOpen(*end)) {
                return block;
            }
            const auto& token = peek();
            const auto text = token.kind == TokenKind::End ? token.text + " " + peek(1).text : token.text;
            error(ErrorCode::UnexpectedEnd, token.position, quote(text) + " without the start of its block");
            skipLine();
            continue;
        }
        parseStatementInto(block);
    }
}

void Parser::parseStatementInto(Block& block) {
    const auto position = peek().position;
    try {
        const Nesting nesting { *this };
        block.push_back(std::make_unique<Statement>(position, parseStatement()));
        // A block without its end stops at the start of another line.
        if (!atStatementEnd() && m_tokens[m_index - 1].kind != TokenKind::EndOfLine) {
            failExpected("the end of the statement");
        }
    } catch (const Abandoned&) {
        skipLine();
    }
}

auto Parser::findBlockEnd() const -> std::optional<BlockKind> {
    switch (peek().kind) {
    case TokenKind::Else:
    case TokenKind::ElseIf:
    case TokenKind::EndIf:
        return BlockKind::If;
    case TokenKind::Case:
        return BlockKind::Select;
    case TokenKind::Next:
        return BlockKind::For;
    case TokenKind::Wend:
        return BlockKind::While;
    case TokenKind::Loop:
        return BlockKind::Do;
    case TokenKind::End:
        break;
    default:
        return std::nullopt;
    }
    switch (peek(1).kind) {
    case TokenKind::If:
        return BlockKind::If;
    case TokenKind::Select:
        return BlockKind::Select;
    case TokenKind::Sub:
        return BlockKind::Sub;
    case TokenKind::Function:
        return BlockKind::Function;
    case TokenKind::Type:
        return BlockKind::Type;
    case TokenKind::Namespace:
        return BlockKind::Namespace;
    default:
        return std::nullopt;
    }
}

auto Parser::isOpen(const BlockKind kind) const -> bool {
    return std::ranges::find(m_open, kind) != m_open.end();
}

auto Parser::isInBlock() const -> bool {
    return std::ranges::any_of(m_open, [](const BlockKind kind) { return kind != BlockKind::Namespace; });
}

auto Parser::expectBlockEnd(const BlockKind kind, const Position start) -> bool {
    if (findBlockEnd() == kind && !at(TokenKind::Else) && !at(TokenKind::ElseIf) && !at(TokenKind::Case)) {
        if (advance().kind == TokenKind::End) {
            advance();
        }
        return true;
    }
    const auto [end, block] = [&]() -> std::pair<std::string_view, std::string_view> {
        switch (kind) {
        case BlockKind::If:
            return { "End If", "If" };
        case BlockKind::Select:
            return { "End Select", "Select Case" };
        case BlockKind::For:
            return { "Next", "For" };
        case BlockKind::While:
            return { "Wend", "While" };
        case BlockKind::Do:
            return { "Loop", "Do" };
        case BlockKind::Sub:
            return { "End Sub", "Sub" };
        case BlockKind::Function:
            return { "End Function", "Function" };
        case BlockKind::Type:
            return { "End Type", "Type" };
        case BlockKind::Namespace:
            return { "End Namespace", "Namespace" };
        }
        return {};
    }();
    error(ErrorCode::MissingEnd, peek().position, "Missing " + quote(end) + " for the " + quote(block) + " in line " + std::to_string(start.line));
    return false;
}

template<typename Read>
void Parser::readHead(const Read& read) {
    try {
        read();
        if (!atStatementEnd()) {
            failExpected("the end of the line");
        }
    } catch (const Abandoned&) {
        skipLine();
    }
}

// ---------------------------------------------------------------------------
// Statements
// ---------------------------------------------------------------------------

auto Parser::parseStatement() -> Statement::Node {
    switch (peek().kind) {
    case TokenKind::Dim:
        return parseDim();
    case TokenKind::Var:
        return parseVar();
    case TokenKind::Const:
        return parseConst();
    case TokenKind::Type:
        return parseType();
    case TokenKind::If:
        return parseIf();
    case TokenKind::Select:
        return parseSelect();
    case TokenKind::For:
        return parseFor();
    case TokenKind::While:
        return parseWhile();
    case TokenKind::Do:
        return parseDo();
    case TokenKind::Exit:
        return parseExit();
    case TokenKind::Continue:
        return parseContinue();
    case TokenKind::Print:
    case TokenKind::Write:
        return parsePrint();
    case TokenKind::Input:
        return parseInput();
    case TokenKind::Line:
        return parseLineInput();
    case TokenKind::Open:
        return CallStatement { .call = parseOpen(false) };
    case TokenKind::Close:
        return parseClose();
    case TokenKind::Get:
    case TokenKind::Put:
        return CallStatement { .call = parseTransfer(false) };
    case TokenKind::Seek:
        return parseSeek();
    case TokenKind::ReDim:
        return parseReDim();
    case TokenKind::Erase:
        return parseErase();
    case TokenKind::Return:
        return parseReturn();
    case TokenKind::End:
        return parseEnd();
    case TokenKind::Namespace:
        return parseNamespace();
    case TokenKind::Using:
        return parseUsing();
    case TokenKind::Name:
    case TokenKind::Dot:
        return parseAssignmentOrCall();
    case TokenKind::Sub:
    case TokenKind::Function:
        if (!atProcedure()) {
            advance();
            advance();
            return ReturnStatement { .form = ReturnStatement::Form::SetResult, .value = parseExpression() };
        }
        return parseProcedure();
    case TokenKind::Refused:
        if (const auto word = toLower(peek().text); word == "private" || word == "public") {
            error(ErrorCode::Unsupported, peek().position, refusal(word));
            advance();
            return parseStatement();
        }
        refuseStatement();
    default:
        failExpected("a statement");
    }
}

auto Parser::parseDim() -> DimStatement {
    advance();
    DimStatement statement { .isShared = accept(TokenKind::Shared), .variables = {} };
    std::optional<TypeName> common;
    if (accept(TokenKind::As)) {
        common = parseTypeName();
    }
    do {
        auto& variable = statement.variables.emplace_back(VariableDeclaration { .position = peek().position, .name = expectNewName("a name"), .typeName = common });
        variable.bounds = parseBounds();
        if (!common) {
            expect(TokenKind::As, "'As' and a type");
            variable.typeName = parseTypeName();
        }
        if (!accept(TokenKind::Equal)) {
            continue;
        }
        if (at(TokenKind::BraceOpen)) {
            const auto position = advance().position;
            if (!variable.bounds) {
                fail(ErrorCode::SyntaxError, position, quote(variable.name) + " isn't an array, write " + quote(variable.name + "(...)"));
            }
            variable.list = parseList();
            expect(TokenKind::BraceClose, "'}'");
        } else {
            variable.value = parseExpression();
        }
    } while (accept(TokenKind::Comma));
    return statement;
}

auto Parser::parseVar() -> DimStatement {
    advance();
    DimStatement statement;
    do {
        auto& variable = statement.variables.emplace_back(VariableDeclaration { .position = peek().position, .name = expectNewName("a name") });
        expect(TokenKind::Equal, "'=' and a value");
        variable.value = parseExpression();
    } while (accept(TokenKind::Comma));
    return statement;
}

auto Parser::parseConst() -> ConstStatement {
    advance();
    ConstStatement statement;
    std::optional<TypeName> common;
    if (accept(TokenKind::As)) {
        common = parseTypeName();
    }
    do {
        auto& constant = statement.constants.emplace_back(ConstantDeclaration { .position = peek().position, .name = expectNewName("a name"), .typeName = common });
        if (!common && accept(TokenKind::As)) {
            constant.typeName = parseTypeName();
        }
        expect(TokenKind::Equal, "'=' and a value");
        constant.value = parseExpression();
    } while (accept(TokenKind::Comma));
    return statement;
}

auto Parser::parseType() -> TypeStatement {
    const auto start = advance().position;
    TypeStatement statement;
    const auto isMisplaced = isInBlock();
    if (isMisplaced) {
        error(ErrorCode::MisplacedStatement, start, "A Type has to be outside of procedures and blocks");
    }
    const OpenBlock open { *this, BlockKind::Type };
    bool isAlias = false;
    readHead([&] {
        statement.name = expectNewName("the name of the type");
        if (isMisplaced) {
            m_program.namesInBrokenLines.insert(toLower(statement.name));
        }
        if (at(TokenKind::As)) {
            isAlias = true;
            fail(ErrorCode::Unsupported, peek().position, "Scripts have no other names for types");
        }
    });
    if (!isAlias) {
        parseFields(statement);
        expectBlockEnd(BlockKind::Type, start);
    }
    return statement;
}

void Parser::parseFields(TypeStatement& type) {
    const auto isField = [&] { return isWord(peek()) && (peek(1).kind == TokenKind::As || peek(1).kind == TokenKind::ParenOpen); };
    // Any word can be the name of a field.
    const auto parseField = [&](const std::optional<TypeName>& common) {
        if (!isWord(peek())) {
            failExpected("the name of a field");
        }
        auto& field = type.fields.emplace_back(FieldDeclaration { .position = peek().position, .name = advance().text });
        field.bounds = parseBounds();
        if (common) {
            field.typeName = *common;
        } else {
            expect(TokenKind::As, "'As' and a type");
            field.typeName = parseTypeName();
        }
        if (at(TokenKind::Equal)) {
            fail(ErrorCode::Unsupported, peek().position, "Fields can't have a default value");
        }
    };

    while (true) {
        while (accept(TokenKind::EndOfLine) || accept(TokenKind::Colon)) {}
        if (at(TokenKind::EndOfFile) || (findBlockEnd() == BlockKind::Type && !isField())) {
            return;
        }
        try {
            if (isField()) {
                parseField({});
            } else {
                const auto isDim = accept(TokenKind::Dim);
                std::optional<TypeName> common;
                if (accept(TokenKind::As)) {
                    common = parseTypeName();
                } else if (!isDim) {
                    if (at(TokenKind::Refused) || atProcedure() || at(TokenKind::Const)) {
                        fail(ErrorCode::Unsupported, peek().position, "A Type has only fields, not " + quote(peek().text));
                    }
                    failExpected("a field");
                }
                do {
                    parseField(common);
                } while (accept(TokenKind::Comma));
            }
            if (!atStatementEnd()) {
                failExpected("the end of the line");
            }
        } catch (const Abandoned&) {
            skipLine();
        }
    }
}

auto Parser::parseIf() -> IfStatement {
    const auto start = peek().position;
    IfStatement statement;
    bool isOneLine = false;

    // The condition of `If` and `ElseIf`.
    const auto readCondition = [&] {
        advance();
        auto& branch = statement.branches.emplace_back();
        try {
            branch.condition = parseExpression();
            expect(TokenKind::Then, "'Then'");
        } catch (const Abandoned&) {
            skipLine();
            // Without `Then` at the end of the line it could be an `If` on one line.
            isOneLine = m_tokens[m_index - 1].kind != TokenKind::Then;
        }
    };

    readCondition();
    if (isOneLine) {
        return statement;
    }
    if (!at(TokenKind::EndOfLine) && !at(TokenKind::Colon) && !at(TokenKind::EndOfFile)) {
        parseIfOnOneLine(statement);
        return statement;
    }

    const OpenBlock open { *this, BlockKind::If };
    const ValueRestorer restore { m_isOneLine };
    m_isOneLine = false;
    statement.branches.back().body = parseBlock();
    while (at(TokenKind::ElseIf)) {
        readCondition();
        statement.branches.back().body = parseBlock();
    }
    if (accept(TokenKind::Else)) {
        statement.otherwise = parseBlock();
    }
    while (at(TokenKind::Else) || at(TokenKind::ElseIf)) {
        error(ErrorCode::UnexpectedEnd, peek().position, quote(peek().text) + " after the 'Else' of the 'If' in line " + std::to_string(start.line));
        skipLine();
        std::ignore = parseBlock();
    }
    expectBlockEnd(BlockKind::If, start);
    return statement;
}

void Parser::parseIfOnOneLine(IfStatement& statement) {
    const ValueRestorer restore { m_isOneLine };
    m_isOneLine = true;
    const auto parseStatements = [&](Block& block) {
        while (true) {
            while (accept(TokenKind::Colon)) {}
            if (at(TokenKind::Else) || at(TokenKind::EndOfLine) || at(TokenKind::EndOfFile)) {
                return;
            }
            parseStatementInto(block);
        }
    };
    parseStatements(statement.branches.back().body);
    if (accept(TokenKind::Else)) {
        parseStatements(statement.otherwise);
    }
}

auto Parser::parseSelect() -> SelectStatement {
    const auto start = advance().position;
    SelectStatement statement;
    const OpenBlock open { *this, BlockKind::Select };
    const ValueRestorer restore { m_isOneLine };
    m_isOneLine = false;
    readHead([&] {
        expect(TokenKind::Case, "'Case'");
        statement.value = parseExpression();
    });

    if (const auto position = peek().position; !parseBlock().empty()) {
        error(ErrorCode::SyntaxError, position, "Expected 'Case' after 'Select Case'");
    }
    bool hasElse = false;
    while (at(TokenKind::Case)) {
        if (hasElse) {
            error(ErrorCode::UnexpectedEnd, peek().position, "'Case Else' has to be the last one");
        }
        advance();
        if (accept(TokenKind::Else)) {
            statement.otherwise = parseBlock();
            hasElse = true;
            continue;
        }
        auto& branch = statement.cases.emplace_back();
        readHead([&] { branch.tests = parseCaseTests(); });
        branch.body = parseBlock();
    }
    expectBlockEnd(BlockKind::Select, start);
    return statement;
}

auto Parser::parseCaseTests() -> std::vector<SelectStatement::Test> {
    std::vector<SelectStatement::Test> tests;
    do {
        auto& test = tests.emplace_back();
        if (accept(TokenKind::Is)) {
            const auto op = findBinary(peek().kind);
            if (!op || op->level != kNotLevel) {
                failExpected("a comparison such as '>'");
            }
            advance();
            test.op = op->op;
            test.value = parseExpression();
        } else {
            test.value = parseExpression();
            if (accept(TokenKind::To)) {
                test.upper = parseExpression();
            }
        }
    } while (accept(TokenKind::Comma));
    return tests;
}

auto Parser::parseFor() -> ForStatement {
    const auto start = advance().position;
    ForStatement statement;
    const OpenBlock open { *this, BlockKind::For };
    readHead([&] {
        if (atWord("each") && peek(1).kind == TokenKind::Name) {
            fail(ErrorCode::Unsupported, peek().position, "Like FreeBASIC, scripts have no 'For Each'. Count with " + quote("For i As Integer = 0 To UBound(list)"));
        }
        statement.position = peek().position;
        statement.name = parsePath(expectName("the name of a variable"));
        if (accept(TokenKind::As)) {
            if (statement.name.contains('.')) {
                fail(ErrorCode::SyntaxError, statement.position, "'For ... As' declares a variable, which can't be in a namespace");
            }
            statement.typeName = parseTypeName();
        }
        expect(TokenKind::Equal, "'='");
        statement.start = parseExpression();
        expect(TokenKind::To, "'To'");
        statement.limit = parseExpression();
        if (accept(TokenKind::Step)) {
            statement.step = parseExpression();
        }
    });
    statement.body = parseBlock();
    parseNext(statement.name, start);
    return statement;
}

void Parser::parseNext(const std::string& name, const Position start) {
    if (!expectBlockEnd(BlockKind::For, start) || !at(TokenKind::Name)) {
        return;
    }
    const auto position = peek().position;
    const auto next = parsePath(advance().text);
    if (!name.empty() && toLower(next) != toLower(name)) {
        error(ErrorCode::SyntaxError, position, "'Next' names " + quote(next) + ", but the 'For' in line " + std::to_string(start.line) + " uses " + quote(name));
    }
    if (at(TokenKind::Comma)) {
        error(ErrorCode::Unsupported, peek().position, "Each 'For' needs its own 'Next'");
        skipLine();
    }
}

auto Parser::parseWhile() -> LoopStatement {
    const auto start = advance().position;
    LoopStatement statement { .isWhile = true };
    const OpenBlock open { *this, BlockKind::While };
    readHead([&] { statement.before = LoopStatement::Condition { .expression = parseExpression() }; });
    statement.body = parseBlock();
    expectBlockEnd(BlockKind::While, start);
    return statement;
}

auto Parser::parseDo() -> LoopStatement {
    const auto start = advance().position;
    LoopStatement statement;
    const OpenBlock open { *this, BlockKind::Do };
    readHead([&] { statement.before = parseLoopCondition(); });
    statement.body = parseBlock();
    if (expectBlockEnd(BlockKind::Do, start)) {
        readHead([&] { statement.after = parseLoopCondition(); });
    }
    return statement;
}

auto Parser::parseLoopCondition() -> std::optional<LoopStatement::Condition> {
    const auto isUntil = at(TokenKind::Until);
    if (!accept(TokenKind::Until) && !accept(TokenKind::While)) {
        return std::nullopt;
    }
    return LoopStatement::Condition { .expression = parseExpression(), .isUntil = isUntil };
}

auto Parser::parseExit() -> Statement::Node {
    advance();
    switch (peek().kind) {
    case TokenKind::For:
        advance();
        return JumpStatement { .isContinue = false, .target = JumpTarget::For };
    case TokenKind::While:
        advance();
        return JumpStatement { .isContinue = false, .target = JumpTarget::While };
    case TokenKind::Do:
        advance();
        return JumpStatement { .isContinue = false, .target = JumpTarget::Do };
    case TokenKind::Select:
        advance();
        return JumpStatement { .isContinue = false, .target = JumpTarget::Select };
    case TokenKind::Sub:
        advance();
        return ReturnStatement { .form = ReturnStatement::Form::ExitSub, .value = {} };
    case TokenKind::Function:
        advance();
        return ReturnStatement { .form = ReturnStatement::Form::ExitFunction, .value = {} };
    default:
        failExpected("For, While, Do, Select, Sub or Function");
    }
}

auto Parser::parseContinue() -> JumpStatement {
    advance();
    if (accept(TokenKind::For)) {
        return { .isContinue = true, .target = JumpTarget::For };
    }
    if (accept(TokenKind::While)) {
        return { .isContinue = true, .target = JumpTarget::While };
    }
    if (accept(TokenKind::Do)) {
        return { .isContinue = true, .target = JumpTarget::Do };
    }
    failExpected("For, While or Do");
}

auto Parser::parseReDim() -> ReDimStatement {
    advance();
    ReDimStatement statement { .isPreserve = accept(TokenKind::Preserve), .items = {} };
    do {
        auto& item = statement.items.emplace_back();
        const auto position = peek().position;
        if (accept(TokenKind::ParenOpen)) {
            if (!atReference()) {
                failExpected("the name of an array");
            }
            item.array = parseReference();
            expect(TokenKind::ParenClose, "')'");
        } else {
            item.array = make(position, NameExpression { .name = expectFirstName("the name of an array"), .arguments = {} });
            while (accept(TokenKind::Dot)) {
                item.array = parseMember(std::move(item.array));
            }
        }
        if (!at(TokenKind::ParenOpen)) {
            failExpected("the bounds of the array");
        }
        auto bounds = parseBounds();
        if (!bounds->upper) {
            fail(ErrorCode::SyntaxError, position, "'ReDim' needs the bounds of the array");
        }
        if (at(TokenKind::Dot)) {
            fail(ErrorCode::SyntaxError, position, "'ReDim' needs parentheses around an array that is found with an index, as in " + quote("ReDim (a(1).b)(5)"));
        }
        item.bounds = std::move(*bounds);
        if (accept(TokenKind::As)) {
            item.typeName = parseTypeName();
        }
    } while (accept(TokenKind::Comma));
    return statement;
}

auto Parser::parseErase() -> EraseStatement {
    advance();
    EraseStatement statement;
    do {
        if (!atReference()) {
            failExpected("the name of an array");
        }
        statement.arrays.push_back(parseReference());
    } while (accept(TokenKind::Comma));
    return statement;
}

auto Parser::parseReturn() -> ReturnStatement {
    advance();
    ReturnStatement statement;
    if (!atStatementEnd()) {
        statement.value = parseExpression();
    }
    return statement;
}

auto Parser::parseEnd() -> EndStatement {
    advance();
    EndStatement statement;
    if (!atStatementEnd()) {
        statement.code = parseExpression();
    }
    return statement;
}

auto Parser::parseAssignmentOrCall() -> Statement::Node {
    const auto start = m_index;
    const auto isFirst = start == 0 || m_tokens[start - 1].kind == TokenKind::EndOfLine;
    auto target = parseReference();
    if (accept(TokenKind::Equal)) {
        return AssignStatement { .target = std::move(target), .op = {}, .value = parseExpression() };
    }
    if (const auto op = findAssignment(peek().kind)) {
        advance();
        return AssignStatement { .target = std::move(target), .op = op, .value = parseExpression() };
    }
    if (atStatementEnd()) {
        const auto isLabelLike = isFirst && at(TokenKind::Colon) && m_index == start + 1;
        return CallStatement { .call = std::move(target), .isLabelLike = isLabelLike };
    }
    // `Foo (1), 2` and `Foo -1`: what follows the name are arguments.
    m_index = start;
    return CallStatement { .call = parseCallWithoutParentheses(), .isLabelLike = false };
}

auto Parser::parseProcedure() -> ProcedureStatement {
    const auto isFunction = at(TokenKind::Function);
    const auto start = advance().position;
    if (isInBlock() || m_isOneLine) {
        fail(ErrorCode::MisplacedStatement, start, "A procedure can't be inside another block");
    }
    auto procedure = std::make_unique<Procedure>();
    const auto kind = isFunction ? BlockKind::Function : BlockKind::Sub;
    const OpenBlock open { *this, kind };
    procedure->position = start;
    procedure->isFunction = isFunction;
    readHead([&] {
        procedure->name = expectNewName("the name of the procedure");
        if (at(TokenKind::ParenOpen)) {
            procedure->parameters = parseParameters();
        }
        if (!isFunction) {
            return;
        }
        expect(TokenKind::As, "'As' and the type of the result");
        procedure->resultName = parseTypeName();
        if (at(TokenKind::ParenOpen)) {
            fail(ErrorCode::Unsupported, peek().position, "A Function can't return an array. Fill one that is a parameter, such as 'result() As String'");
        }
    });
    procedure->body = parseBlock();
    expectBlockEnd(kind, start);
    return { .procedure = m_program.procedures.emplace_back(std::move(procedure)).get() };
}

auto Parser::parseParameters() -> std::vector<ParameterDeclaration> {
    std::vector<ParameterDeclaration> parameters;
    advance();
    if (accept(TokenKind::ParenClose)) {
        return parameters;
    }
    do {
        std::optional<bool> isByRef;
        if (accept(TokenKind::ByRef)) {
            isByRef = true;
        } else if (accept(TokenKind::ByVal)) {
            isByRef = false;
        }
        auto& parameter = parameters.emplace_back(ParameterDeclaration { .position = peek().position, .name = expectName("the name of a parameter") });
        parameter.isByRef = isByRef;
        if (accept(TokenKind::ParenOpen)) {
            expect(TokenKind::ParenClose, "')'");
            parameter.isArray = true;
        }
        expect(TokenKind::As, "'As' and a type");
        parameter.typeName = parseTypeName();
        if (accept(TokenKind::Equal)) {
            parameter.defaultValue = parseExpression();
        }
    } while (accept(TokenKind::Comma));
    expect(TokenKind::ParenClose, "')'");
    return parameters;
}

auto Parser::parseNamespace() -> NamespaceStatement {
    const auto start = advance().position;
    if (isInBlock() || m_isOneLine) {
        fail(ErrorCode::MisplacedStatement, start, "A Namespace can't be inside of a procedure or block");
    }
    NamespaceStatement statement;
    const OpenBlock open { *this, BlockKind::Namespace };
    readHead([&] {
        statement.path = expectName("the name of the namespace");
        while (accept(TokenKind::Dot)) {
            statement.path += "." + expectName("a name after '.'");
        }
    });
    statement.body = parseBlock();
    expectBlockEnd(BlockKind::Namespace, start);
    return statement;
}

auto Parser::parseUsing() -> UsingStatement {
    advance();
    UsingStatement statement;
    do {
        const auto position = peek().position;
        statement.items.push_back({ .position = position, .path = parsePath(expectFirstName("the name of a namespace")) });
    } while (accept(TokenKind::Comma));
    return statement;
}

// ---------------------------------------------------------------------------
// Parts of statements
// ---------------------------------------------------------------------------

auto Parser::parseTypeName() -> TypeName {
    TypeName name { .position = peek().position };
    switch (peek().kind) {
    case TokenKind::TypeBoolean:
        name.base = BaseType::Boolean;
        break;
    case TokenKind::TypeInteger:
        name.base = BaseType::Integer;
        break;
    case TokenKind::TypeDouble:
        name.base = BaseType::Double;
        break;
    case TokenKind::TypeString:
        name.base = BaseType::String;
        break;
    case TokenKind::Name:
    case TokenKind::Dot:
        name.base = BaseType::Record;
        name.record = parsePath(expectFirstName("a type"));
        return name;
    default:
        failExpected("a type");
    }
    advance();
    return name;
}

auto Parser::parseBounds() -> std::optional<Bounds> {
    if (!accept(TokenKind::ParenOpen)) {
        return std::nullopt;
    }
    Bounds bounds;
    if (accept(TokenKind::ParenClose)) {
        return bounds;
    }
    if (accept(TokenKind::Ellipsis)) {
        bounds.fromList = true;
    } else if (toLower(peek().text) == "any" && peek(1).kind == TokenKind::ParenClose) {
        advance();
    } else {
        bounds.upper = parseExpression();
        if (accept(TokenKind::To)) {
            bounds.lower = std::exchange(bounds.upper, nullptr);
            bounds.upper = parseExpression();
        }
        if (at(TokenKind::Comma)) {
            fail(ErrorCode::Unsupported, peek().position, "Arrays have one dimension");
        }
    }
    expect(TokenKind::ParenClose, "')'");
    return bounds;
}

auto Parser::parseList() -> std::vector<ExpressionPtr> {
    std::vector<ExpressionPtr> list;
    do {
        list.push_back(parseExpression());
    } while (accept(TokenKind::Comma));
    return list;
}

// ---------------------------------------------------------------------------
// Expressions
// ---------------------------------------------------------------------------

auto Parser::parseExpression(const int level) -> ExpressionPtr {
    auto left = parseOperand();
    while (const auto binary = findBinary(peek().kind)) {
        if (binary->level < level) {
            break;
        }
        advance();
        auto right = parseExpression(binary->level + 1);
        const auto position = left->position;
        const auto depth = std::max(left->depth, right->depth);
        left = make(position, BinaryExpression { .op = binary->op, .left = std::move(left), .right = std::move(right) }, depth);
    }
    return left;
}

auto Parser::parseOperand() -> ExpressionPtr {
    const Nesting nesting { *this };
    const auto position = peek().position;

    const auto unary = [&](const UnaryOperator op, const int level) {
        advance();
        auto operand = parseExpression(level);
        const auto depth = operand->depth;
        return make(position, UnaryExpression { .op = op, .operand = std::move(operand) }, depth);
    };
    const auto bound = [&](const bool isUpper) {
        advance();
        expect(TokenKind::ParenOpen, "'('");
        auto array = parseExpression();
        expect(TokenKind::ParenClose, "')'");
        const auto depth = array->depth;
        return make(position, BoundExpression { .isUpper = isUpper, .array = std::move(array) }, depth);
    };

    switch (peek().kind) {
    case TokenKind::Minus:
        return unary(UnaryOperator::Negate, kSignLevel);
    case TokenKind::Plus:
        return unary(UnaryOperator::Plus, kSignLevel);
    case TokenKind::Not:
        return unary(UnaryOperator::Not, kNotLevel);
    case TokenKind::Integer:
        return make(position, LiteralExpression { .value = advance().integer });
    case TokenKind::Double:
        return make(position, LiteralExpression { .value = advance().number });
    case TokenKind::String:
        return make(position, LiteralExpression { .value = advance().text });
    case TokenKind::True:
    case TokenKind::False:
        return make(position, LiteralExpression { .value = advance().kind == TokenKind::True });
    case TokenKind::LBound:
        return bound(false);
    case TokenKind::UBound:
        return bound(true);
    case TokenKind::ParenOpen: {
        advance();
        auto expression = parseExpression();
        expect(TokenKind::ParenClose, "')'");
        return expression;
    }
    case TokenKind::IIf: {
        advance();
        expect(TokenKind::ParenOpen, "'('");
        auto condition = parseExpression();
        expect(TokenKind::Comma, "','");
        auto whenTrue = parseExpression();
        expect(TokenKind::Comma, "','");
        auto whenFalse = parseExpression();
        expect(TokenKind::ParenClose, "')'");
        const auto depth = std::max({ condition->depth, whenTrue->depth, whenFalse->depth });
        return make(position, IIfExpression { .condition = std::move(condition), .whenTrue = std::move(whenTrue), .whenFalse = std::move(whenFalse) }, depth);
    }
    case TokenKind::Name:
    case TokenKind::Dot:
        return parseReference();
    case TokenKind::Open:
        return parseOpen(true);
    case TokenKind::Close:
        return parseCloseFunction();
    case TokenKind::Get:
    case TokenKind::Put:
        return parseTransfer(true);
    case TokenKind::Input:
        return parseInputFunction();
    case TokenKind::Seek:
    case TokenKind::TypeString:
        // Functions with the name of a statement or type.
        if (peek(1).kind == TokenKind::ParenOpen) {
            return parseReference();
        }
        [[fallthrough]];
    default:
        failExpected("a value");
    }
}

auto Parser::parseReference() -> ExpressionPtr {
    const auto position = peek().position;
    auto reference = make(position, NameExpression { .name = at(TokenKind::Dot) ? expectFirstName({}) : advance().text, .arguments = {} });
    bool hasArguments = false;
    while (true) {
        if (accept(TokenKind::Dot)) {
            reference = parseMember(std::move(reference));
            hasArguments = false;
        } else if (!hasArguments && accept(TokenKind::ParenOpen)) {
            setArguments(*reference, at(TokenKind::ParenClose) ? std::vector<ExpressionPtr> {} : parseList());
            expect(TokenKind::ParenClose, "')'");
            hasArguments = true;
        } else {
            return reference;
        }
    }
}

auto Parser::parseCallWithoutParentheses() -> ExpressionPtr {
    const auto position = peek().position;
    auto call = make(position, NameExpression { .name = at(TokenKind::Dot) ? expectFirstName({}) : advance().text, .arguments = {} });
    while (accept(TokenKind::Dot)) {
        call = parseMember(std::move(call));
    }
    setArguments(*call, parseList());
    return call;
}

auto Parser::parseMember(ExpressionPtr base) -> ExpressionPtr {
    // Any word can be the name of a field.
    if (!isWord(peek())) {
        failExpected("a name after '.'");
    }
    const auto position = base->position;
    const auto depth = base->depth;
    const auto& token = advance();
    return make(position, MemberExpression { .base = std::move(base), .position = token.position, .name = token.text, .arguments = {} }, depth);
}

void Parser::setArguments(Expression& call, std::vector<ExpressionPtr> arguments) {
    setDepth(call, std::max(call.depth - 1, depthOf(arguments)));
    if (auto* name = call.as<NameExpression>()) {
        name->arguments = std::move(arguments);
    } else {
        call.as<MemberExpression>()->arguments = std::move(arguments);
    }
}

auto Parser::make(const Position position, Expression::Node node, const int childDepth) -> ExpressionPtr {
    auto expression = std::make_unique<Expression>(position, std::move(node));
    setDepth(*expression, childDepth);
    return expression;
}

auto Parser::depthOf(const std::vector<ExpressionPtr>& list) -> int {
    int depth = 0;
    for (const auto& expression : list) {
        depth = std::max(depth, expression->depth);
    }
    return depth;
}

void Parser::setDepth(Expression& expression, const int childDepth) {
    expression.depth = childDepth + 1;
    if (expression.depth > kMaxDepth) {
        fail(ErrorCode::NestedTooDeeply, expression.position, "The expression is nested too deeply, or too long");
    }
}

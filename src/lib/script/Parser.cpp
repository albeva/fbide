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

/// A name or a reserved word, as written.
auto isWord(const Token& token) -> bool {
    return token.kind != TokenKind::String && !token.text.empty();
}

/// The type that a word stands for, or `Invalid`.
auto simpleTypeOf(const TokenKind word) -> BaseType {
    switch (word) {
    case TokenKind::TypeBoolean:
        return BaseType::Boolean;
    case TokenKind::TypeInteger:
        return BaseType::Integer;
    case TokenKind::TypeDouble:
        return BaseType::Double;
    case TokenKind::TypeString:
        return BaseType::String;
    default:
        return BaseType::Invalid;
    }
}

auto refusal(const std::string_view word) -> std::string {
    return "Scripts don't support " + quote(word) + ": " + std::string { findReservedWord(word)->hint };
}

/// FreeBASIC blocks that scripts don't have. `End` and the same word end them.
constexpr std::array<std::string_view, 6> kRefusedBlocks { "asm", "class", "extern", "scope", "union", "with" };

/// Words that can be the name of a member of an `Enum`, as in FreeBASIC.
constexpr std::array<std::string_view, 24> kMemberWords {
    "close", "erase", "err", "false", "get", "gosub", "input", "lbound", "line", "lock", "on", "open",
    "option", "preserve", "print", "put", "redim", "resume", "seek", "sizeof", "true", "ubound", "unlock", "write"
};

} // namespace

/// How messages call a block, and the tokens that end it.
struct Parser::BlockInfo {
    BlockKind kind;
    std::string_view start;
    std::string_view end;
    TokenKind token;
    TokenKind afterEnd = {}; ///< The second word, when `token` is `End`.
};

auto Parser::blocks() -> std::span<const BlockInfo> {
    static constexpr std::array kBlocks {
        BlockInfo { .kind = BlockKind::If, .start = "If", .end = "End If", .token = TokenKind::End, .afterEnd = TokenKind::If },
        BlockInfo { .kind = BlockKind::Select, .start = "Select Case", .end = "End Select", .token = TokenKind::End, .afterEnd = TokenKind::Select },
        BlockInfo { .kind = BlockKind::For, .start = "For", .end = "Next", .token = TokenKind::Next },
        BlockInfo { .kind = BlockKind::While, .start = "While", .end = "Wend", .token = TokenKind::Wend },
        BlockInfo { .kind = BlockKind::Do, .start = "Do", .end = "Loop", .token = TokenKind::Loop },
        BlockInfo { .kind = BlockKind::Sub, .start = "Sub", .end = "End Sub", .token = TokenKind::End, .afterEnd = TokenKind::Sub },
        BlockInfo { .kind = BlockKind::Function, .start = "Function", .end = "End Function", .token = TokenKind::End, .afterEnd = TokenKind::Function },
        BlockInfo { .kind = BlockKind::Type, .start = "Type", .end = "End Type", .token = TokenKind::End, .afterEnd = TokenKind::Type },
        BlockInfo { .kind = BlockKind::Enum, .start = "Enum", .end = "End Enum", .token = TokenKind::End, .afterEnd = TokenKind::Enum },
        BlockInfo { .kind = BlockKind::Namespace, .start = "Namespace", .end = "End Namespace", .token = TokenKind::End, .afterEnd = TokenKind::Namespace },
    };
    return kBlocks;
}

// ---------------------------------------------------------------------------
// Tokens and errors
// ---------------------------------------------------------------------------

class Parser::Nesting final {
public:
    NO_COPY_AND_MOVE(Nesting)
    explicit Nesting(Parser& parser)
    : m_parser(parser) {
        if (parser.m_nesting >= kMaxNesting) {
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
        path += "." + expectMemberName().text;
    }
    return path;
}

auto Parser::expectMemberName() -> const Token& {
    if (!isWord(peek())) {
        failExpected("a name after '.'");
    }
    return advance();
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
    m_brokenLine = peek().position.line;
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
    m_program.main.targets = std::move(m_targets);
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
            if (m_brokenLine == 0) { // It could have the start.
                error(ErrorCode::UnexpectedEnd, token.position, quote(text) + " without the start of its block");
            }
            const auto before = m_brokenLine;
            skipLine();
            if (m_open.empty()) {
                m_brokenLine = before; // It wasn't meant for an open block, so it explains no other error.
            }
            continue;
        }
        parseStatementInto(block);
    }
}

void Parser::parseStatementInto(Block& block) {
    const auto position = peek().position;
    try {
        const Nesting nesting { *this };
        auto statement = std::make_unique<Statement>(position, parseStatement());
        // A block without its end stops at the start of another line.
        const auto isComplete = atStatementEnd() || m_tokens[m_index - 1].kind == TokenKind::EndOfLine;
        // The checker has nothing useful to say about half of a call. Others can
        // declare names that later lines use.
        if (isComplete || (!std::holds_alternative<CallStatement>(statement->node) && !std::holds_alternative<AssignStatement>(statement->node))) {
            block.push_back(std::move(statement));
        }
        if (!isComplete) {
            failExpected("the end of the statement");
        }
    } catch (const Abandoned&) {
        skipLine();
    }
}

auto Parser::findBlockEnd() const -> std::optional<BlockKind> {
    if (at(TokenKind::Else) || at(TokenKind::ElseIf) || at(TokenKind::EndIf)) {
        return BlockKind::If;
    }
    if (at(TokenKind::Case)) {
        return BlockKind::Select;
    }
    for (const auto& block : blocks()) {
        if (at(block.token) && (block.token != TokenKind::End || peek(1).kind == block.afterEnd)) {
            return block.kind;
        }
    }
    return std::nullopt;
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
    if (m_brokenLine < start.line) { // Otherwise a line in the block could have the end.
        const auto block = std::ranges::find(blocks(), kind, &BlockInfo::kind);
        error(ErrorCode::MissingEnd, peek().position, "Missing " + quote(block->end) + " for the " + quote(block->start) + " in line " + std::to_string(start.line));
    }
    return false;
}

template<typename Read>
auto Parser::readHead(const Read& read) -> bool {
    try {
        read();
        if (!atStatementEnd()) {
            failExpected("the end of the line");
        }
        return true;
    } catch (const Abandoned&) {
        skipLine();
        return false;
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
    case TokenKind::Enum:
        return parseEnum();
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
    case TokenKind::Continue:
        return parseJump();
    case TokenKind::Goto:
        return parseGoto();
    case TokenKind::On:
        return parseOnError();
    case TokenKind::Err:
        return parseSetErr();
    case TokenKind::Print:
    case TokenKind::Write:
        return parsePrint();
    case TokenKind::Input:
    case TokenKind::Line:
        return parseInput();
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
    case TokenKind::Swap:
        return parseSwap();
    case TokenKind::Return:
        advance();
        return ReturnStatement { .value = atStatementEnd() ? nullptr : parseExpression() };
    case TokenKind::End:
        advance();
        return EndStatement { .code = atStatementEnd() ? nullptr : parseExpression() };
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
    const auto common = parseOptionalType();
    do {
        auto& variable = statement.variables.emplace_back(VariableDeclaration { .position = peek().position, .name = expectNewName("a name"), .typeName = common });
        variable.bounds = parseBounds();
        if (!common) {
            variable.typeName = parseTypeAfterAs();
        }
        if (!accept(TokenKind::Equal)) {
            continue;
        }
        if (at(TokenKind::BraceOpen)) {
            advance();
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
    const auto common = parseOptionalType();
    do {
        auto& constant = statement.constants.emplace_back(ConstantDeclaration { .position = peek().position, .name = expectNewName("a name"), .typeName = common });
        if (!common) {
            constant.typeName = parseOptionalType();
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
        field.typeName = common ? *common : parseTypeAfterAs();
        if (at(TokenKind::Equal)) {
            fail(ErrorCode::Unsupported, peek().position, "Fields can't have a default value");
        }
    };

    bool hasUnknownLine = false;
    while (true) {
        while (accept(TokenKind::EndOfLine) || accept(TokenKind::Colon)) {}
        const auto isEnd = findBlockEnd() == BlockKind::Type || atProcedure() || at(TokenKind::Namespace);
        if (at(TokenKind::EndOfFile) || (isEnd && !isField())) {
            return;
        }
        if (hasUnknownLine && !isField()) {
            skipLine(); // That line could have been the end, and this one after it.
            continue;
        }
        try {
            if (isField()) {
                parseField({});
            } else {
                const auto isDim = accept(TokenKind::Dim);
                const auto common = parseOptionalType();
                if (!common && !isDim) {
                    if (at(TokenKind::Refused) || at(TokenKind::Const)) {
                        fail(ErrorCode::Unsupported, peek().position, "A Type has only fields, not " + quote(peek().text));
                    }
                    hasUnknownLine = true;
                    failExpected("a field or 'End Type'");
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

auto Parser::parseEnum() -> EnumStatement {
    const auto start = advance().position;
    EnumStatement statement;
    const auto isMisplaced = isInBlock() || m_isOneLine;
    if (isMisplaced) {
        error(ErrorCode::MisplacedStatement, start, "An Enum has to be outside of procedures and blocks");
    }
    const OpenBlock open { *this, BlockKind::Enum };
    readHead([&] {
        if (at(TokenKind::Name) && !atWord("explicit")) {
            statement.name = expectNewName({});
        }
        if (atWord("explicit")) {
            advance();
            statement.isExplicit = true;
        }
    });
    const auto before = m_diagnostics.size();
    parseMembers(statement);
    if (statement.members.empty() && m_diagnostics.size() == before) {
        error(ErrorCode::SyntaxError, start, "An Enum needs at least one name");
    }
    if (isMisplaced) {
        m_program.namesInBrokenLines.insert(toLower(statement.name));
        for (const auto& member : statement.members) {
            m_program.namesInBrokenLines.insert(toLower(member.name));
        }
    }
    expectBlockEnd(BlockKind::Enum, start);
    return statement;
}

void Parser::parseMembers(EnumStatement& statement) {
    const auto isMember = [&] {
        const auto next = peek(1).kind;
        return isWord(peek()) && (next == TokenKind::EndOfLine || next == TokenKind::EndOfFile || next == TokenKind::Colon || next == TokenKind::Comma || next == TokenKind::Equal);
    };
    const auto parseMember = [&] {
        constexpr std::string_view kExpected = "a name or 'End Enum'";
        if (!at(TokenKind::Name) && !isMember()) {
            failExpected(kExpected);
        }
        const auto position = peek().position;
        const auto isMemberWord = std::ranges::find(kMemberWords, toLower(peek().text)) != kMemberWords.end();
        auto name = isMemberWord ? advance().text : expectName(kExpected);
        auto& member = statement.members.emplace_back(EnumStatement::Member { .position = position, .name = std::move(name) });
        if (accept(TokenKind::Equal)) {
            member.value = parseExpression();
        }
    };

    bool hasUnknownLine = false;
    while (true) {
        while (accept(TokenKind::EndOfLine) || accept(TokenKind::Colon)) {}
        if (at(TokenKind::EndOfFile) || findBlockEnd() == BlockKind::Enum || atProcedure() || at(TokenKind::Namespace)) {
            return;
        }
        if (!isMember()) {
            if (hasUnknownLine) {
                skipLine(); // The unknown line could have been the end, and this one after it.
                continue;
            }
            hasUnknownLine = true;
        }
        try {
            do {
                parseMember();
            } while (accept(TokenKind::Comma) && !at(TokenKind::EndOfLine)); // A comma can be the last thing in a line.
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
        const auto isFirst = advance().kind == TokenKind::If;
        auto& branch = statement.branches.emplace_back();
        try {
            branch.condition = parseExpression();
            if (!isFirst || !at(TokenKind::Goto)) { // `If a Goto b` needs no `Then`.
                expect(TokenKind::Then, "'Then'");
            }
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
        if (accept(TokenKind::As)) {
            expect(TokenKind::Const, "'Const'");
            statement.isConst = true;
        }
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
        readHead([&] { branch.tests = parseCaseTests(statement.isConst); });
        branch.body = parseBlock();
    }
    expectBlockEnd(BlockKind::Select, start);
    return statement;
}

auto Parser::parseCaseTests(const bool isConst) -> std::vector<SelectStatement::Test> {
    std::vector<SelectStatement::Test> tests;
    do {
        auto& test = tests.emplace_back();
        if (isConst && at(TokenKind::Is)) {
            fail(ErrorCode::SyntaxError, peek().position, "'Is' can't be used in 'Select Case As Const'");
        }
        if (accept(TokenKind::Is)) {
            const auto* binary = findBinary(peek().kind);
            if (binary == nullptr || binary->level != kNotLevel) {
                failExpected("a comparison such as '>'");
            }
            advance();
            test.op = binary->op;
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

auto Parser::parseJump() -> Statement::Node {
    const auto isContinue = advance().kind == TokenKind::Continue;
    if (!isContinue && accept(TokenKind::Sub)) {
        return ReturnStatement { .form = ReturnStatement::Form::ExitSub, .value = {} };
    }
    if (!isContinue && accept(TokenKind::Function)) {
        return ReturnStatement { .form = ReturnStatement::Form::ExitFunction, .value = {} };
    }
    if (!isContinue && accept(TokenKind::Select)) {
        return JumpStatement { .isContinue = false, .target = JumpTarget::Select };
    }
    for (const auto& [word, target] : { std::pair { TokenKind::For, JumpTarget::For }, std::pair { TokenKind::While, JumpTarget::While }, std::pair { TokenKind::Do, JumpTarget::Do } }) {
        if (accept(word)) {
            return JumpStatement { .isContinue = isContinue, .target = target };
        }
    }
    failExpected(isContinue ? "For, While or Do" : "For, While, Do, Select, Sub or Function");
}

auto Parser::parseGoto() -> GotoStatement {
    advance();
    const auto position = peek().position;
    return { .position = position, .label = expectLabel() };
}

auto Parser::parseOnError() -> OnErrorStatement {
    const auto start = advance().position;
    OnErrorStatement statement;
    if (atWord("local")) {
        advance();
        statement.isLocal = true;
    }
    if (!atWord("error")) {
        fail(ErrorCode::Unsupported, start, "Scripts have only 'On Error Goto'. Use 'Select Case' to choose by a number");
    }
    advance();
    if (atWord("resume")) {
        fail(ErrorCode::Unsupported, peek().position, "Like FreeBASIC, scripts have no 'On Error Resume Next'. Use the result, as in 'If Open(...) <> 0 Then'");
    }
    expect(TokenKind::Goto, "'Goto'");
    statement.position = peek().position;
    if (at(TokenKind::Integer) && peek().integer == 0) {
        advance();
    } else {
        statement.label = expectLabel();
    }
    return statement;
}

auto Parser::expectLabel() -> std::string {
    if (at(TokenKind::Integer)) {
        fail(ErrorCode::Unsupported, peek().position, "Scripts have no line numbers. Write a name, and the same name with ':' at the start of a line");
    }
    auto name = expectName("the name of a label");
    m_targets.insert(toLower(name));
    return name;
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
        if (at(TokenKind::Dot) || at(TokenKind::ParenOpen)) {
            fail(ErrorCode::SyntaxError, position, "'ReDim' needs parentheses around an array that is found with an index, as in " + quote("ReDim (a(1).b)(5)"));
        }
        if (!bounds->upper) {
            fail(ErrorCode::SyntaxError, position, "'ReDim' needs the bounds of the array");
        }
        item.bounds = std::move(*bounds);
        item.typeName = parseOptionalType();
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

auto Parser::parseSwap() -> SwapStatement {
    advance();
    SwapStatement statement { .left = parseExpression() };
    expect(TokenKind::Comma, "','");
    statement.right = parseExpression();
    return statement;
}

auto Parser::parseAssignmentOrCall() -> Statement::Node {
    const auto start = m_index;
    const auto isFirst = start == 0 || m_tokens[start - 1].kind == TokenKind::EndOfLine;
    auto target = parseReference();
    if (accept(TokenKind::Equal)) {
        return AssignStatement { .target = std::move(target), .op = {}, .value = parseExpression() };
    }
    if (const auto* assignment = findAssignment(peek().kind)) {
        advance();
        return AssignStatement { .target = std::move(target), .op = assignment->op, .value = parseExpression() };
    }
    if (atStatementEnd()) {
        CallStatement call { .call = std::move(target) };
        if (isFirst && at(TokenKind::Colon) && m_index == start + 1) {
            const auto& name = m_tokens[start].text;
            m_program.labels.insert(toLower(name));
            return LabelStatement { .name = name, .call = std::move(call) };
        }
        return call;
    }
    // `Foo (1), 2` and `Foo -1`: what follows the name are arguments.
    m_index = start;
    return CallStatement { .call = parseCallWithoutParentheses() };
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
    procedure->hasSignature = readHead([&] {
        procedure->name = expectNewName("the name of the procedure");
        if (at(TokenKind::ParenOpen)) {
            procedure->parameters = parseParameters();
        }
        if (!isFunction) {
            return;
        }
        expect(TokenKind::As, "'As' and the type of the result");
        procedure->resultName = parseTypeName();
    });
    // Its jumps have nothing to do with those around it.
    auto outer = std::exchange(m_targets, {});
    procedure->body = parseBlock();
    procedure->targets = std::exchange(m_targets, std::move(outer));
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
        if (at(TokenKind::ParenOpen)) {
            parameter.container = parseContainer();
        }
        parameter.typeName = parseTypeAfterAs();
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
    auto type = parseTypeWithoutContainers();
    while (at(TokenKind::ParenOpen)) {
        type.containers.push_back(parseContainer());
    }
    if (type.base == BaseType::String && at(TokenKind::Star)) {
        fail(ErrorCode::Unsupported, peek().position, "A String has any length, leave out '*' and the number");
    }
    return type;
}

auto Parser::parseContainer() -> TypeName {
    const auto position = advance().position;
    TypeName key { .position = position, .base = BaseType::None };
    if (!at(TokenKind::ParenClose)) {
        key = parseTypeWithoutContainers();
    }
    expect(TokenKind::ParenClose, "')'");
    return key;
}

auto Parser::parseTypeWithoutContainers() -> TypeName {
    const auto position = peek().position;
    if (const auto base = simpleTypeOf(peek().kind); base != BaseType::Invalid) {
        advance();
        return { .position = position, .base = base };
    }
    if (!atReference()) {
        failExpected("a type");
    }
    return { .position = position, .base = BaseType::Record, .record = parsePath(expectFirstName({})) };
}

auto Parser::parseOptionalType() -> std::optional<TypeName> {
    return accept(TokenKind::As) ? std::optional { parseTypeName() } : std::nullopt;
}

auto Parser::parseTypeAfterAs() -> TypeName {
    expect(TokenKind::As, "'As' and a type");
    return parseTypeName();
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
    } else if (simpleTypeOf(peek().kind) != BaseType::Invalid && peek(1).kind == TokenKind::ParenClose) {
        bounds.key = parseTypeWithoutContainers();
    } else if (atWord("any") && peek(1).kind == TokenKind::ParenClose) {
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

auto Parser::parseArguments() -> std::vector<ExpressionPtr> {
    std::vector<ExpressionPtr> list;
    do {
        const auto isAny = atWord("any");
        if (isAny) {
            advance();
        }
        list.push_back(parseExpression());
        list.back()->isAny = isAny;
    } while (accept(TokenKind::Comma));
    return list;
}

// ---------------------------------------------------------------------------
// Expressions
// ---------------------------------------------------------------------------

auto Parser::parseExpression(const int level) -> ExpressionPtr {
    auto left = parseOperand();
    while (const auto* binary = findBinary(peek().kind)) {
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
    case TokenKind::UBound: {
        const auto isUpper = advance().kind == TokenKind::UBound;
        expect(TokenKind::ParenOpen, "'('");
        auto array = parseExpression();
        expect(TokenKind::ParenClose, "')'");
        const auto depth = array->depth;
        return make(position, BoundExpression { .isUpper = isUpper, .array = std::move(array) }, depth);
    }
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
    case TokenKind::Err:
        return parseReference();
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
            continue;
        }
        if (!accept(TokenKind::ParenOpen)) {
            return reference;
        }
        auto arguments = at(TokenKind::ParenClose) ? std::vector<ExpressionPtr> {} : parseArguments();
        expect(TokenKind::ParenClose, "')'");
        if (hasArguments) {
            const auto depth = std::max(reference->depth, depthOf(arguments));
            reference = make(position, IndexExpression { .base = std::move(reference), .arguments = std::move(arguments) }, depth);
        } else {
            setArguments(*reference, std::move(arguments));
        }
        hasArguments = true;
    }
}

auto Parser::parseCallWithoutParentheses() -> ExpressionPtr {
    const auto position = peek().position;
    auto call = make(position, NameExpression { .name = at(TokenKind::Dot) ? expectFirstName({}) : advance().text, .arguments = {} });
    while (accept(TokenKind::Dot)) {
        call = parseMember(std::move(call));
    }
    setArguments(*call, parseArguments());
    return call;
}

auto Parser::parseMember(ExpressionPtr base) -> ExpressionPtr {
    const auto position = base->position;
    const auto depth = base->depth;
    const auto& token = expectMemberName();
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

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Parser.hpp"
using namespace fbide::script;

// ---------------------------------------------------------------------------
// Statements that write or read values
// ---------------------------------------------------------------------------

auto Parser::parsePrint() -> Statement::Node {
    const auto position = peek().position;
    const auto isWrite = advance().kind == TokenKind::Write;
    if (!at(TokenKind::Hash)) {
        return PrintStatement { .isWrite = isWrite, .items = parsePrintItems(isWrite) };
    }

    using enum PrintStatement::Separator;
    const auto textOf = [](const PrintStatement::Separator separator) -> std::string {
        if (separator == None) {
            return "";
        }
        return separator == Comma ? "," : ";";
    };
    // One call for each value, with what follows it.
    FileStatement statement { .number = parseFileNumber() };
    const auto addCall = [&](std::string name, ExpressionPtr value, std::string after) {
        std::vector<ExpressionPtr> arguments;
        arguments.push_back(value == nullptr ? make(position, LiteralExpression { .value = "" }) : std::move(value));
        arguments.push_back(make(position, LiteralExpression { .value = std::move(after) }));
        statement.calls.push_back(makeStatement(position, std::move(name), std::move(arguments)));
    };
    expect(TokenKind::Comma, "','");
    auto items = parsePrintItems(isWrite);
    for (auto& item : items) {
        addCall(isWrite ? "Write #" : "Print #", std::move(item.value), textOf(item.separator));
    }
    if (items.empty()) {
        addCall("Print #", nullptr, ""); // An empty line.
    }
    return statement;
}

auto Parser::parsePrintItems(const bool isWrite) -> std::vector<PrintStatement::Item> {
    std::vector<PrintStatement::Item> items;
    if (at(TokenKind::Using)) {
        fail(ErrorCode::Unsupported, peek().position, "Scripts have no 'Print Using'. Join the text with '&'");
    }
    while (!atStatementEnd()) {
        auto& item = items.emplace_back();
        if (isWrite || (!at(TokenKind::Semicolon) && !at(TokenKind::Comma))) {
            item.value = parseExpression();
        }
        if (!isWrite && accept(TokenKind::Semicolon)) {
            item.separator = PrintStatement::Separator::Semicolon;
        } else if (accept(TokenKind::Comma)) {
            item.separator = PrintStatement::Separator::Comma;
        } else {
            break;
        }
    }
    return items;
}

auto Parser::parseInput() -> FileStatement {
    const auto position = advance().position;
    if (!at(TokenKind::Hash)) {
        fail(ErrorCode::Unsupported, position, "Scripts can't ask for input. " + quote("Input #1, name") + " reads from a file");
    }
    FileStatement statement { .number = parseFileNumber() };
    expect(TokenKind::Comma, "','");
    do {
        const auto start = peek().position;
        std::vector<ExpressionPtr> arguments;
        arguments.push_back(parseTarget());
        statement.calls.push_back(makeStatement(start, "Input #", std::move(arguments)));
    } while (accept(TokenKind::Comma));
    return statement;
}

auto Parser::parseLineInput() -> FileStatement {
    const auto position = advance().position;
    expect(TokenKind::Input, "'Input'");
    if (!at(TokenKind::Hash)) {
        fail(ErrorCode::Unsupported, position, "Scripts can't ask for input. " + quote("Line Input #1, text") + " reads from a file");
    }
    FileStatement statement { .number = parseFileNumber() };
    expect(TokenKind::Comma, "','");
    std::vector<ExpressionPtr> arguments;
    arguments.push_back(parseTarget());
    statement.calls.push_back(makeStatement(position, "Line Input #", std::move(arguments)));
    return statement;
}

auto Parser::parseTarget() -> ExpressionPtr {
    if (!atReference()) {
        failExpected("a variable");
    }
    return parseReference();
}

// ---------------------------------------------------------------------------
// Open and Close
// ---------------------------------------------------------------------------

auto Parser::parseOpen(const bool isFunction) -> ExpressionPtr {
    const auto position = advance().position;
    // `Pipe` can also be a variable with the name of a file.
    const auto isPipe = atWord("pipe") && peek(1).kind != TokenKind::For && peek(1).kind != TokenKind::Comma && peek(1).kind != TokenKind::Dot;
    if (isPipe) {
        advance();
    }
    for (const std::string_view device : { "com", "cons", "lpt", "scrn" }) {
        if (atWord(device)) {
            fail(ErrorCode::Unsupported, peek().position, "Scripts can't open devices such as " + quote(peek().text));
        }
    }
    if (isFunction) {
        expect(TokenKind::ParenOpen, "'('");
    }
    // In the function, the parts can have commas between them.
    const auto separate = [&] { return isFunction && accept(TokenKind::Comma); };

    std::vector<ExpressionPtr> arguments;
    const auto addText = [&](std::string text) { arguments.push_back(make(position, LiteralExpression { .value = std::move(text) })); };
    arguments.push_back(parseExpression());
    separate();
    expect(TokenKind::For, "'For' and a mode such as 'Input'");
    const auto modePosition = peek().position;
    auto mode = parseOpenMode();
    separate();
    ExpressionPtr encoding;
    if (!isPipe && atWord("encoding")) {
        advance();
        encoding = parseExpression();
        separate();
    }
    auto access = parseAccess();
    separate();
    if (isPipe) {
        const auto isBinary = mode == "binary";
        if (mode == "append" || (isBinary && access != "read" && access != "write")) {
            fail(ErrorCode::SyntaxError, modePosition, "'Open Pipe' needs 'For Input', 'For Output', or 'For Binary' with 'Access Read' or 'Access Write'");
        }
        if (isBinary) {
            mode = access == "read" ? "input" : "output";
        }
        addText(std::move(mode));
    } else {
        addText(std::move(mode));
        addText(std::move(access));
        arguments.push_back(encoding != nullptr ? std::move(encoding) : make(position, LiteralExpression { .value = "ascii" }));
    }
    if (at(TokenKind::Shared)) {
        fail(ErrorCode::Unsupported, peek().position, "Scripts can't lock files, leave out " + quote(peek().text));
    }
    expect(TokenKind::As, "'As' and the number of the file");
    arguments.push_back(parseFileNumber());
    if (atWord("len")) {
        fail(ErrorCode::Unsupported, peek().position, "'Len' is only for 'Random' files, leave it out");
    }
    if (isFunction) {
        expect(TokenKind::ParenClose, "')'");
    }
    return makeStatement(position, isPipe ? "Open Pipe" : "Open", std::move(arguments));
}

auto Parser::parseOpenMode() -> std::string {
    for (const std::string_view mode : { "input", "output", "append", "binary" }) {
        if (atWord(mode)) {
            advance();
            return std::string { mode };
        }
    }
    if (atWord("random")) {
        fail(ErrorCode::Unsupported, peek().position, "Scripts have no 'Random' files, use 'Binary'");
    }
    failExpected("Input, Output, Append or Binary");
}

auto Parser::parseAccess() -> std::string {
    if (!atWord("access")) {
        return {};
    }
    advance();
    const auto acceptWord = [&](const std::string_view word) {
        const auto isThere = atWord(word);
        if (isThere) {
            advance();
        }
        return isThere;
    };
    if (acceptWord("read")) {
        return acceptWord("write") ? "read write" : "read";
    }
    if (acceptWord("write")) {
        return "write";
    }
    failExpected("Read, Write or Read Write");
}

auto Parser::parseClose() -> FileStatement {
    const auto position = advance().position;
    FileStatement statement;
    if (atStatementEnd()) {
        statement.calls.push_back(makeStatement(position, "Close", {}));
        return statement;
    }
    do {
        std::vector<ExpressionPtr> arguments;
        arguments.push_back(parseFileNumber());
        statement.calls.push_back(makeStatement(position, "Close", std::move(arguments)));
    } while (accept(TokenKind::Comma));
    return statement;
}

auto Parser::parseCloseFunction() -> ExpressionPtr {
    const auto position = advance().position;
    expect(TokenKind::ParenOpen, "'('");
    std::vector<ExpressionPtr> arguments;
    if (!at(TokenKind::ParenClose)) {
        arguments.push_back(parseFileNumber());
    }
    expect(TokenKind::ParenClose, "')'");
    return makeStatement(position, "Close", std::move(arguments));
}

// ---------------------------------------------------------------------------
// Bytes and positions
// ---------------------------------------------------------------------------

auto Parser::parseTransfer(const bool isFunction) -> ExpressionPtr {
    const auto& word = advance();
    const auto isGet = word.kind == TokenKind::Get;
    const auto name = isGet ? "Get" : "Put";
    if (isFunction) {
        expect(TokenKind::ParenOpen, "'('");
    }
    std::vector<ExpressionPtr> arguments;
    arguments.push_back(parseFileNumber());
    expect(TokenKind::Comma, "','");
    // Without a position it goes on where it is.
    arguments.push_back(at(TokenKind::Comma) ? make(peek().position, LiteralExpression { .value = 0 }) : parseExpression());
    expect(TokenKind::Comma, "','");
    arguments.push_back(isGet ? parseTarget() : parseExpression());
    if (accept(TokenKind::Comma)) {
        if (!isGet || !at(TokenKind::Comma)) {
            fail(ErrorCode::Unsupported, peek().position, quote(name) + " takes one value or a whole array, leave out the amount");
        }
        advance();
        arguments.push_back(parseTarget());
    }
    if (isFunction) {
        expect(TokenKind::ParenClose, "')'");
    }
    return makeStatement(word.position, name, std::move(arguments));
}

auto Parser::parseSeek() -> CallStatement {
    const auto position = advance().position;
    std::vector<ExpressionPtr> arguments;
    arguments.push_back(parseFileNumber());
    expect(TokenKind::Comma, "','");
    arguments.push_back(parseExpression());
    return { .call = makeStatement(position, "Seek #", std::move(arguments)) };
}

auto Parser::parseInputFunction() -> ExpressionPtr {
    const auto& word = advance();
    expect(TokenKind::ParenOpen, "'('");
    std::vector<ExpressionPtr> arguments;
    arguments.push_back(parseExpression());
    if (at(TokenKind::ParenClose)) {
        fail(ErrorCode::Unsupported, word.position, "Scripts can't ask for input. " + quote("Input(5, #1)") + " reads from a file");
    }
    expect(TokenKind::Comma, "','");
    arguments.push_back(parseFileNumber());
    expect(TokenKind::ParenClose, "')'");
    const auto depth = depthOf(arguments);
    return make(word.position, NameExpression { .name = word.text, .arguments = std::move(arguments) }, depth);
}

// ---------------------------------------------------------------------------
// Parts of these statements
// ---------------------------------------------------------------------------

auto Parser::parseFileNumber() -> ExpressionPtr {
    accept(TokenKind::Hash);
    return parseExpression();
}

auto Parser::makeStatement(const Position position, std::string name, std::vector<ExpressionPtr> arguments) -> ExpressionPtr {
    const auto depth = depthOf(arguments);
    return make(position, NameExpression { .name = std::move(name), .arguments = std::move(arguments), .isStatement = true }, depth);
}

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Parser.hpp"
using namespace fbide::script;

template<typename... Arguments>
auto Parser::makeStatement(const Position position, std::string name, Arguments... arguments) -> ExpressionPtr {
    std::vector<ExpressionPtr> list;
    const auto add = [&](ExpressionPtr argument) {
        if (argument != nullptr) {
            list.push_back(std::move(argument));
        }
    };
    (add(std::move(arguments)), ...);
    const auto depth = depthOf(list);
    return make(position, NameExpression { .name = std::move(name), .arguments = std::move(list), .isStatement = true }, depth);
}

auto Parser::makeText(const Position position, std::string text) -> ExpressionPtr {
    return make(position, LiteralExpression { .value = std::move(text) });
}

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
        statement.calls.push_back(makeStatement(position, std::move(name), value == nullptr ? makeText(position, "") : std::move(value), makeText(position, std::move(after))));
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
    const auto position = peek().position;
    const auto isLine = accept(TokenKind::Line);
    expect(TokenKind::Input, "'Input'");
    if (!at(TokenKind::Hash)) {
        fail(ErrorCode::Unsupported, position, "Scripts can't ask for input. " + quote(isLine ? "Line Input #1, text" : "Input #1, name") + " reads from a file");
    }
    FileStatement statement { .number = parseFileNumber() };
    expect(TokenKind::Comma, "','");
    do {
        const auto start = isLine ? position : peek().position;
        statement.calls.push_back(makeStatement(start, isLine ? "Line Input #" : "Input #", parseTarget()));
    } while (!isLine && accept(TokenKind::Comma));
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
    for (const std::string_view device : { "com", "cons", "err", "lpt", "scrn" }) {
        if (atWord(device)) {
            fail(ErrorCode::Unsupported, peek().position, "Scripts can't open devices such as " + quote(peek().text));
        }
    }
    if (isFunction) {
        expect(TokenKind::ParenOpen, "'('");
    }
    // In the function, the parts can have commas between them.
    const auto separate = [&] { return isFunction && accept(TokenKind::Comma); };

    auto path = parseExpression();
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
    } else if (encoding == nullptr) {
        encoding = makeText(position, "ascii");
    }
    if (at(TokenKind::Shared)) {
        fail(ErrorCode::Unsupported, peek().position, "Scripts can't lock files, leave out " + quote(peek().text));
    }
    expect(TokenKind::As, "'As' and the number of the file");
    auto number = parseFileNumber();
    if (atWord("len")) {
        fail(ErrorCode::Unsupported, peek().position, "'Len' is only for 'Random' files, leave it out");
    }
    if (isFunction) {
        expect(TokenKind::ParenClose, "')'");
    }
    return makeStatement(position, isPipe ? "Open Pipe" : "Open", std::move(path), makeText(position, std::move(mode)), isPipe ? nullptr : makeText(position, std::move(access)), std::move(encoding), std::move(number));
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
    do {
        // Only the first can be missing, which closes all files.
        const auto isAll = statement.calls.empty() && atStatementEnd();
        statement.calls.push_back(makeStatement(position, "Close", isAll ? nullptr : parseFileNumber()));
    } while (accept(TokenKind::Comma));
    return statement;
}

auto Parser::parseCloseFunction() -> ExpressionPtr {
    const auto position = advance().position;
    expect(TokenKind::ParenOpen, "'('");
    auto number = at(TokenKind::ParenClose) ? nullptr : parseFileNumber();
    expect(TokenKind::ParenClose, "')'");
    return makeStatement(position, "Close", std::move(number));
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
    auto number = parseFileNumber();
    expect(TokenKind::Comma, "','");
    // Without a position it goes on where it is.
    auto position = at(TokenKind::Comma) ? make(peek().position, LiteralExpression { .value = 0 }) : parseExpression();
    expect(TokenKind::Comma, "','");
    auto value = isGet ? parseTarget() : parseExpression();
    ExpressionPtr bytesRead;
    if (accept(TokenKind::Comma)) {
        if (!isGet || !at(TokenKind::Comma)) {
            fail(ErrorCode::Unsupported, peek().position, quote(name) + " takes one value or a whole array, leave out the amount");
        }
        advance();
        bytesRead = parseTarget();
    }
    if (isFunction) {
        expect(TokenKind::ParenClose, "')'");
    }
    return makeStatement(word.position, name, std::move(number), std::move(position), std::move(value), std::move(bytesRead));
}

auto Parser::parseSetErr() -> CallStatement {
    const auto position = advance().position;
    expect(TokenKind::Equal, "'=' and a number");
    return { .call = makeStatement(position, "Err =", parseExpression()) };
}

auto Parser::parseSeek() -> CallStatement {
    const auto position = advance().position;
    auto number = parseFileNumber();
    expect(TokenKind::Comma, "','");
    return { .call = makeStatement(position, "Seek #", std::move(number), parseExpression()) };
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

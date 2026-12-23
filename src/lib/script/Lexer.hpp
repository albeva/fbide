//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "script/Token.hpp"

namespace fbide::script {

/**
 * Turns the text of a script into tokens.
 *
 * Not related to `lexer::StyleLexer`, whose word classes depend on the user's
 * keyword settings. After an error the lexer continues with a token that
 * doesn't cause more errors, so all of them are found in one go.
 */
class Lexer final {
public:
    NO_COPY_AND_MOVE(Lexer)

    /// Read `source`, and add errors to `diagnostics`. Both must outlive this.
    Lexer(std::string_view source, std::vector<Diagnostic>& diagnostics);

    /// All tokens. The last one is `EndOfFile`, after an `EndOfLine`.
    [[nodiscard]] auto tokenize() -> std::vector<Token>;

private:
    [[nodiscard]] auto peek(std::size_t offset = 0) const -> char;
    [[nodiscard]] auto position() const -> Position;
    [[nodiscard]] auto atLineEnd() const -> bool;
    /// Go past the line end at the current character.
    void newLine();
    void skipLine();
    void skipBlockComment();

    void readToken();
    void readWord();
    void readNumber();
    /// `&H`, `&O` and `&B`. False when it is the operator `&` instead.
    [[nodiscard]] auto readRadixNumber() -> bool;
    void readString(bool escapes);
    /// Escape sequence after its backslash.
    void readEscape(std::string& value, Position start);
    void readSymbol();

    void add(TokenKind kind, Position start, std::string text = {});
    void error(ErrorCode code, Position where, std::string message);

    std::string_view m_source;
    std::vector<Diagnostic>& m_diagnostics;
    std::vector<Token> m_tokens;
    std::size_t m_offset = 0;
    std::size_t m_lineStart = 0;
    int m_line = 1;
};

} // namespace fbide::script

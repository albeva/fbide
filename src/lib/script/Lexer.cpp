//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Lexer.hpp"
#include <charconv>
#include "script/Value.hpp"
using namespace fbide::script;

namespace {

void appendUtf8(std::string& text, const int code) {
    const auto put = [&](const int byte) { text += static_cast<char>(byte); };
    if (code < 0x80) {
        put(code);
    } else if (code < 0x800) {
        put(0xC0 | (code >> 6));
        put(0x80 | (code & 0x3F));
    } else {
        put(0xE0 | (code >> 12));
        put(0x80 | ((code >> 6) & 0x3F));
        put(0x80 | (code & 0x3F));
    }
}

struct Symbol {
    std::string_view text;
    TokenKind kind;
};

/// Longer ones first.
constexpr std::array kSymbols {
    Symbol { "...", TokenKind::Ellipsis },
    Symbol { "<>", TokenKind::NotEqual },
    Symbol { "<=", TokenKind::LessEqual },
    Symbol { ">=", TokenKind::GreaterEqual },
    Symbol { "+=", TokenKind::PlusAssign },
    Symbol { "-=", TokenKind::MinusAssign },
    Symbol { "*=", TokenKind::StarAssign },
    Symbol { "/=", TokenKind::SlashAssign },
    Symbol { "\\=", TokenKind::BackslashAssign },
    Symbol { "^=", TokenKind::CaretAssign },
    Symbol { "&=", TokenKind::AmpersandAssign },
    Symbol { "+", TokenKind::Plus },
    Symbol { "-", TokenKind::Minus },
    Symbol { "*", TokenKind::Star },
    Symbol { "/", TokenKind::Slash },
    Symbol { "\\", TokenKind::Backslash },
    Symbol { "^", TokenKind::Caret },
    Symbol { "&", TokenKind::Ampersand },
    Symbol { "=", TokenKind::Equal },
    Symbol { "<", TokenKind::Less },
    Symbol { ">", TokenKind::Greater },
    Symbol { "(", TokenKind::ParenOpen },
    Symbol { ")", TokenKind::ParenClose },
    Symbol { "{", TokenKind::BraceOpen },
    Symbol { "}", TokenKind::BraceClose },
    Symbol { ",", TokenKind::Comma },
    Symbol { ";", TokenKind::Semicolon },
    Symbol { ":", TokenKind::Colon },
    Symbol { ".", TokenKind::Dot },
    Symbol { "?", TokenKind::Print },
    Symbol { "#", TokenKind::Hash },
};

} // namespace

Lexer::Lexer(const std::string_view source, std::vector<Diagnostic>& diagnostics)
: m_source(source)
, m_diagnostics(diagnostics) {}

auto Lexer::tokenize() -> std::vector<Token> {
    if (m_source.starts_with("\xEF\xBB\xBF")) {
        m_source.remove_prefix(3);
    }
    while (m_offset < m_source.size()) {
        readToken();
    }
    add(TokenKind::EndOfLine, position());
    add(TokenKind::EndOfFile, position());
    return std::move(m_tokens);
}

auto Lexer::peek(const std::size_t offset) const -> char {
    const auto index = m_offset + offset;
    return index < m_source.size() ? m_source[index] : '\0';
}

auto Lexer::position() const -> Position {
    return { .line = m_line, .column = static_cast<int>(m_offset - m_lineStart) + 1 };
}

auto Lexer::atLineEnd() const -> bool {
    return m_offset >= m_source.size() || peek() == '\n' || peek() == '\r';
}

void Lexer::newLine() {
    m_offset += peek() == '\r' && peek(1) == '\n' ? 2 : 1;
    m_lineStart = m_offset;
    m_line++;
}

void Lexer::skipLine() {
    while (!atLineEnd()) {
        m_offset++;
    }
}

void Lexer::skipBlockComment() {
    const auto start = position();
    int depth = 0;
    while (m_offset < m_source.size()) {
        if (peek() == '/' && peek(1) == '\'') {
            depth++;
            m_offset += 2;
        } else if (peek() == '\'' && peek(1) == '/') {
            m_offset += 2;
            if (--depth == 0) {
                return;
            }
        } else if (atLineEnd()) {
            newLine();
        } else {
            m_offset++;
        }
    }
    error(ErrorCode::UnterminatedComment, start, "Comment without '/");
}

void Lexer::readToken() {
    const auto ch = peek();
    if (atLineEnd()) {
        add(TokenKind::EndOfLine, position());
        newLine();
    } else if (ch == ' ' || ch == '\t') {
        m_offset++;
    } else if (ch == '\'') {
        skipLine();
    } else if (ch == '/' && peek(1) == '\'') {
        skipBlockComment();
    } else if (ch == '_' && !isNameCharacter(peek(1))) {
        // Continues the line. FreeBASIC ignores everything after it as well.
        skipLine();
        if (m_offset < m_source.size()) {
            newLine();
        }
    } else if (isNameStart(ch)) {
        readWord();
    } else if (isDigit(ch) || (ch == '.' && isDigit(peek(1)))) {
        readNumber();
    } else if (ch == '"') {
        readString(false);
    } else if (ch == '!' && peek(1) == '"') {
        m_offset++;
        readString(true);
    } else if (ch != '&' || !readRadixNumber()) {
        readSymbol();
    }
}

void Lexer::readWord() {
    const auto start = position();
    const auto from = m_offset;
    while (isNameCharacter(peek())) {
        m_offset++;
    }
    std::string text { m_source.substr(from, m_offset - from) };
    if (toLower(text) == "rem") {
        skipLine();
        return;
    }
    const auto* word = findReservedWord(text);
    add(word == nullptr ? TokenKind::Name : word->kind, start, std::move(text));
}

void Lexer::readNumber() {
    const auto start = position();
    const auto from = m_offset;
    bool isDouble = false;
    const auto skipDigits = [&] {
        while (isDigit(peek())) {
            m_offset++;
        }
    };
    skipDigits();
    if (peek() == '.' && peek(1) != '.') {
        isDouble = true;
        m_offset++;
        skipDigits();
    }
    if (const auto ch = peek(); ch == 'e' || ch == 'E' || ch == 'd' || ch == 'D') {
        const std::size_t sign = peek(1) == '+' || peek(1) == '-' ? 1 : 0;
        if (isDigit(peek(1 + sign))) {
            isDouble = true;
            m_offset += 1 + sign;
            skipDigits();
        }
    }
    const auto text = m_source.substr(from, m_offset - from);

    if (isNameCharacter(peek())) {
        while (isNameCharacter(peek())) {
            m_offset++;
        }
        error(ErrorCode::InvalidNumber, start, "Invalid number '" + std::string { m_source.substr(from, m_offset - from) } + "'");
        add(TokenKind::Integer, start);
        return;
    }
    if (isDouble) {
        add(TokenKind::Double, start);
        m_tokens.back().number = parseDouble(text);
        return;
    }
    std::int64_t value = 0;
    if (std::from_chars(text.data(), text.data() + text.size(), value).ec != std::errc {}) {
        error(ErrorCode::NumberTooLarge, start, "The number " + std::string { text } + " is too large for an Integer");
    }
    add(TokenKind::Integer, start);
    m_tokens.back().integer = value;
}

auto Lexer::readRadixNumber() -> bool {
    const auto start = position();
    if (isDigit(peek(1))) {
        // Octal in FreeBASIC, but more likely a missing space after an operator.
        error(ErrorCode::InvalidNumber, start, "Write a space after the operator &, or &O for an octal number");
        m_offset++;
        add(TokenKind::Ampersand, start);
        return true;
    }
    const auto radix = radixOf(peek(1));
    if (radix == 0) {
        return false;
    }
    std::size_t length = 2;
    std::uint64_t value = 0;
    bool overflow = false;
    while (isNameCharacter(peek(length))) {
        const auto digit = digitValue(peek(length));
        if (digit < 0 || digit >= radix) {
            return false;
        }
        const auto next = (value * static_cast<std::uint64_t>(radix)) + static_cast<std::uint64_t>(digit);
        overflow = overflow || (next - static_cast<std::uint64_t>(digit)) / static_cast<std::uint64_t>(radix) != value;
        value = next;
        length++;
    }
    if (length == 2) {
        return false;
    }
    if (overflow) {
        error(ErrorCode::NumberTooLarge, start, "The number " + std::string { m_source.substr(m_offset, length) } + " is too large for an Integer");
    }
    m_offset += length;
    add(TokenKind::Integer, start);
    m_tokens.back().integer = static_cast<std::int64_t>(value);
    return true;
}

void Lexer::readString(const bool escapes) {
    const auto start = position();
    std::string value;
    m_offset++;
    while (true) {
        if (atLineEnd()) {
            error(ErrorCode::UnterminatedString, start, "Text without closing quote");
            break;
        }
        const auto ch = peek();
        m_offset++;
        if (ch == '"') {
            if (peek() != '"') {
                break;
            }
            m_offset++;
            value += ch;
        } else if (ch == '\\' && escapes) {
            readEscape(value, start);
        } else {
            value += ch;
        }
    }
    add(TokenKind::String, start, std::move(value));
}

void Lexer::readEscape(std::string& value, const Position start) {
    const auto where = Position { .line = start.line, .column = position().column - 1 };
    const auto invalid = [&](const std::string& message) { error(ErrorCode::InvalidEscape, where, message); };
    // Up to `count` digits. No digit at all is an error.
    const auto number = [&](const int radix, const int count) -> int {
        int result = 0;
        int found = 0;
        for (; found < count; found++) {
            const auto digit = digitValue(peek());
            if (digit < 0 || digit >= radix) {
                break;
            }
            result = result * radix + digit;
            m_offset++;
        }
        if (found == 0) {
            invalid("Escape sequence without digits");
        }
        return result;
    };
    const auto byte = [&](const int code) {
        if (code > 255) {
            invalid("Escape sequence for a value above 255");
        }
        value += static_cast<char>(code);
    };

    if (atLineEnd()) {
        return; // Reported as a string without its end.
    }
    if (isDigit(peek())) {
        byte(number(10, 3));
        return;
    }
    const auto ch = peek();
    m_offset++;
    switch (ch) {
    case 'a':
        value += '\a';
        break;
    case 'b':
        value += '\b';
        break;
    case 'f':
        value += '\f';
        break;
    case 'l':
    case 'n':
        value += '\n';
        break;
    case 'r':
        value += '\r';
        break;
    case 't':
        value += '\t';
        break;
    case 'v':
        value += '\v';
        break;
    case '\\':
    case '\'':
    case '"':
        value += ch;
        break;
    case 'u': {
        const auto code = number(16, 4);
        if (code >= 0xD800 && code <= 0xDFFF) {
            invalid("Write the character itself instead of half of a surrogate pair");
        }
        appendUtf8(value, code);
        break;
    }
    case '&': {
        const auto radix = radixOf(peek());
        if (radix == 0) {
            invalid("Unknown escape sequence");
            break;
        }
        m_offset++;
        const auto octalOrBinary = radix == 8 ? 3 : 8;
        byte(number(radix, radix == 16 ? 2 : octalOrBinary));
        break;
    }
    default:
        invalid("Unknown escape sequence");
        break;
    }
}

void Lexer::readSymbol() {
    const auto start = position();
    const auto rest = m_source.substr(m_offset);
    const auto isDirective = rest.starts_with('#') && (m_tokens.empty() || m_tokens.back().kind == TokenKind::EndOfLine);
    for (const auto& symbol : kSymbols) {
        if (isDirective) {
            break;
        }
        if (rest.starts_with(symbol.text)) {
            m_offset += symbol.text.size();
            add(symbol.kind, start);
            return;
        }
    }

    const auto ch = peek();
    if (isDirective) {
        error(ErrorCode::Unsupported, start, "Scripts have no preprocessor");
    } else if (ch == '@') {
        error(ErrorCode::Unsupported, start, "Scripts have no pointers");
    } else if (ch > ' ' && ch < '\x7F') {
        error(ErrorCode::UnexpectedCharacter, start, std::string { "Unexpected character '" } + ch + "'");
    } else {
        error(ErrorCode::UnexpectedCharacter, start, "Unexpected character, only text and comments can have it");
    }
    // One error is enough for a line that isn't a script at all.
    skipLine();
    add(TokenKind::Invalid, start);
}

void Lexer::add(const TokenKind kind, const Position start, std::string text) {
    m_tokens.push_back({ .kind = kind, .position = start, .text = std::move(text) });
}

void Lexer::error(const ErrorCode code, const Position where, std::string message) {
    m_diagnostics.push_back({ .code = code, .position = where, .message = std::move(message) });
}

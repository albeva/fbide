//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "script/Diagnostic.hpp"

namespace fbide::script {

enum class TokenKind : std::uint8_t {
    EndOfFile,
    EndOfLine,
    Invalid, ///< Already reported by the lexer.
    Refused, ///< FreeBASIC word that scripts don't support.
    Name,
    Integer,
    Double,
    String,

    // Words
    And,
    AndAlso,
    As,
    ByRef,
    ByVal,
    Case,
    Close,
    Const,
    Continue,
    Dim,
    Do,
    Else,
    ElseIf,
    End,
    EndIf,
    Enum,
    Eqv,
    Erase,
    Err,
    Exit,
    False,
    For,
    Function,
    Get,
    Goto,
    If,
    IIf,
    Imp,
    Input,
    Is,
    LBound,
    Line,
    Loop,
    Mod,
    Namespace,
    Next,
    Not,
    On,
    Open,
    Or,
    OrElse,
    Preserve,
    Print,
    Put,
    ReDim,
    Return,
    Seek,
    Select,
    Shared,
    Shl,
    Shr,
    Step,
    Sub,
    Swap,
    Then,
    To,
    True,
    Type,
    TypeBoolean,
    TypeDouble,
    TypeInteger,
    TypeString,
    UBound,
    Until,
    Using,
    Var,
    Wend,
    While,
    Write,
    Xor,

    // Characters
    Ampersand,
    AmpersandAssign,
    Backslash,
    BackslashAssign,
    BraceClose,
    BraceOpen,
    Caret,
    CaretAssign,
    Colon,
    Comma,
    Dot,
    Ellipsis,
    Equal,
    Greater,
    GreaterEqual,
    Hash,
    Less,
    LessEqual,
    Minus,
    MinusAssign,
    NotEqual,
    ParenClose,
    ParenOpen,
    Plus,
    PlusAssign,
    Semicolon,
    Slash,
    SlashAssign,
    Star,
    StarAssign,
};

struct Token {
    TokenKind kind = TokenKind::EndOfFile;
    Position position;
    std::string text;         ///< Word as written, or the value of a string.
    std::int64_t integer = 0; ///< Value of an `Integer`.
    double number = 0;        ///< Value of a `Double`.
};

/// A word that can't be used as a name.
struct ReservedWord {
    std::string_view text; ///< In lower case.
    TokenKind kind;
    std::string_view hint = {}; ///< For `Refused`: what to do instead, or why.
};

/// All reserved words.
[[nodiscard]] auto reservedWords() -> const std::vector<ReservedWord>&;

/// Find a reserved word, ignoring case.
[[nodiscard]] auto findReservedWord(std::string_view word) -> const ReservedWord*;

/// Whether a reserved word is also the name of a function, as in `Seek(1)`.
[[nodiscard]] constexpr auto isFunctionWord(const TokenKind kind) -> bool {
    return kind == TokenKind::TypeString || kind == TokenKind::Seek || kind == TokenKind::Input || kind == TokenKind::Err;
}

/// Lower case of the ASCII letters. Names are compared in this form.
[[nodiscard]] auto toLower(std::string_view text) -> std::string;

/// Letter or underscore, as a name starts.
[[nodiscard]] constexpr auto isNameStart(const char ch) -> bool {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_';
}

[[nodiscard]] constexpr auto isDigit(const char ch) -> bool {
    return ch >= '0' && ch <= '9';
}

[[nodiscard]] constexpr auto isNameCharacter(const char ch) -> bool {
    return isNameStart(ch) || isDigit(ch);
}

/// Value of a digit up to base 16, or -1.
[[nodiscard]] constexpr auto digitValue(const char ch) -> int {
    if (isDigit(ch)) {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return ch - 'a' + 10;
    }
    if (ch >= 'A' && ch <= 'F') {
        return ch - 'A' + 10;
    }
    return -1;
}

/// Base of a number that starts with `&` and this letter, or 0.
[[nodiscard]] constexpr auto radixOf(const char ch) -> int {
    switch (ch) {
    case 'h':
    case 'H':
        return 16;
    case 'o':
    case 'O':
        return 8;
    case 'b':
    case 'B':
        return 2;
    default:
        return 0;
    }
}

} // namespace fbide::script

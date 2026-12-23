//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"

namespace fbide::script {

/// Place in the source text. Both count from 1, columns count bytes.
struct Position {
    int line = 1;
    int column = 1;

    [[nodiscard]] auto operator<=>(const Position&) const = default;
};

/// Kind of an error. The numbers are stable: add new ones at the end of a
/// group, and never reuse a number.
enum class ErrorCode : std::uint16_t {
    // Reading the text
    UnexpectedCharacter = 100,
    UnterminatedString = 101,
    UnterminatedComment = 102,
    InvalidNumber = 103,
    NumberTooLarge = 104,
    InvalidEscape = 105,

    // Grammar
    SyntaxError = 200,
    Unsupported = 201,   ///< Part of FreeBASIC that scripts don't have.
    MissingEnd = 202,    ///< Block without its `End If`, `Next`, ...
    UnexpectedEnd = 203, ///< `End If`, `Next`, ... without its block.
    NestedTooDeeply = 204,

    // Names and types
    UnknownName = 300,
    DuplicateName = 301,
    TypeMismatch = 302,
    ArgumentCount = 303,
    AmbiguousCall = 304,
    NotAssignable = 305,
    NotConstant = 306,
    WrongUse = 307, ///< Name used as something that it isn't.
    MisplacedStatement = 308,
    AmbiguousName = 309, ///< Several namespaces of `Using` have the name.

    // Running
    IndexOutOfBounds = 400,
    DivisionByZero = 401,
    NumberOutOfRange = 402,
    InvalidBounds = 403,
    HostError = 404,      ///< A function of the host failed.
    IgnoredFailure = 405, ///< A failed status that the script didn't look at.
    TooManyCalls = 406,
    OutOfMemory = 407,
};

/// An error in a script, or one that stopped it.
struct Diagnostic {
    ErrorCode code;
    Position position;
    std::string message; ///< English, without a full stop.
};

/// A name or word in a message.
[[nodiscard]] inline auto quote(const std::string_view text) -> std::string {
    return "'" + std::string { text } + "'";
}

} // namespace fbide::script

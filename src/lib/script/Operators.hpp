//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include <expected>
#include "script/Token.hpp"
#include "script/Value.hpp"

namespace fbide::script {

enum class UnaryOperator : std::uint8_t {
    Negate,
    Plus,
    Not,
};

enum class BinaryOperator : std::uint8_t {
    Power,
    Multiply,
    Divide,
    IntegerDivide,
    Modulo,
    ShiftLeft,
    ShiftRight,
    Add,
    Subtract,
    Concat,
    Equal,
    NotEqual,
    Less,
    Greater,
    LessEqual,
    GreaterEqual,
    And,
    Or,
    Xor,
    Eqv,
    Imp,
    AndAlso,
    OrElse,
};

/// Operators that take and give the same types.
enum class OperatorKind : std::uint8_t {
    Text,         ///< Joins two texts, or whatever they are as text.
    Arithmetic,   ///< Integers or doubles.
    Real,         ///< Calculates with doubles.
    Whole,        ///< Calculates with integers.
    Equality,     ///< Compares any two values of a kind.
    Order,        ///< The same without booleans.
    Logic,        ///< Integers bit by bit, or booleans.
    ShortCircuit, ///< Logic that leaves out the right operand when it can.
};

/// What the language says about an operator with two operands.
struct BinaryInfo {
    BinaryOperator op;
    OperatorKind kind;
    int level;             ///< The higher, the tighter it binds. See the table in the design.
    std::string_view text; ///< As a script writes it.
    TokenKind token;
    std::optional<TokenKind> assignment = {}; ///< `+=` and similar.
};

/// Find an operator by the token between its operands, or nullptr.
[[nodiscard]] auto findBinary(TokenKind token) -> const BinaryInfo*;
/// Find the operator of `+=` and similar, or nullptr.
[[nodiscard]] auto findAssignment(TokenKind token) -> const BinaryInfo*;

/// What an operator does with the types of its operands.
struct OperatorTypes {
    BaseType operand; ///< Both operands are converted to this first.
    BaseType result;
};

/// Types for an operator, or nullopt when it doesn't accept these operands.
[[nodiscard]] auto findTypes(UnaryOperator op, const Type& operand) -> std::optional<OperatorTypes>;
[[nodiscard]] auto findTypes(BinaryOperator op, const Type& left, const Type& right) -> std::optional<OperatorTypes>;

/// Whether this compares, so that its result is true or false.
[[nodiscard]] constexpr auto isComparison(const BinaryOperator op) -> bool {
    return op >= BinaryOperator::Equal && op <= BinaryOperator::GreaterEqual;
}

/// The comparison that is true when `op` is false. Not for `nan`.
[[nodiscard]] constexpr auto oppositeOf(const BinaryOperator op) -> BinaryOperator {
    using enum BinaryOperator;
    constexpr std::array kPairs { std::pair { Equal, NotEqual }, std::pair { Less, GreaterEqual }, std::pair { Greater, LessEqual } };
    for (const auto& [one, other] : kPairs) {
        if (op == one || op == other) {
            return op == one ? other : one;
        }
    }
    return op;
}

/// FreeBASIC's number for true and false.
[[nodiscard]] constexpr auto truth(const bool value) -> std::int64_t {
    return value ? -1 : 0;
}

/// Integer arithmetic wraps around, which only unsigned numbers do in C++.
template<typename Operation>
[[nodiscard]] constexpr auto wrapping(const std::int64_t left, const std::int64_t right, const Operation& operation) -> std::int64_t {
    return static_cast<std::int64_t>(operation(static_cast<std::uint64_t>(left), static_cast<std::uint64_t>(right)));
}

/// Result of a comparison.
template<typename T>
[[nodiscard]] constexpr auto compare(const BinaryOperator op, const T& left, const T& right) -> bool {
    switch (op) {
    case BinaryOperator::Equal:
        return left == right;
    case BinaryOperator::NotEqual:
        return left != right;
    case BinaryOperator::Less:
        return left < right;
    case BinaryOperator::Greater:
        return left > right;
    case BinaryOperator::LessEqual:
        return left <= right;
    default:
        return left >= right;
    }
}

/// Calculate. The operands have the type that `findTypes` gave.
[[nodiscard]] auto apply(UnaryOperator op, const Value& operand) -> Value;
[[nodiscard]] auto apply(BinaryOperator op, const Value& left, const Value& right) -> std::expected<Value, ErrorCode>;
/// The same for two numbers, but not for comparisons.
[[nodiscard]] auto calculate(BinaryOperator op, std::int64_t left, std::int64_t right) -> std::expected<std::int64_t, ErrorCode>;
[[nodiscard]] auto calculate(BinaryOperator op, double left, double right) -> double;

/// Convert a simple value to another simple type.
[[nodiscard]] auto convert(const Value& value, BaseType target) -> std::expected<Value, ErrorCode>;

/// As a script writes it.
[[nodiscard]] auto operatorText(BinaryOperator op) -> std::string_view;
[[nodiscard]] auto operatorText(UnaryOperator op) -> std::string_view;

/// Message for an error of `apply` or `convert`.
[[nodiscard]] auto describe(ErrorCode code) -> std::string;

} // namespace fbide::script

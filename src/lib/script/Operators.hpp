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

/// Calculate. The operands have the type that `findTypes` gave.
[[nodiscard]] auto apply(UnaryOperator op, const Value& operand) -> Value;
[[nodiscard]] auto apply(BinaryOperator op, const Value& left, const Value& right) -> std::expected<Value, ErrorCode>;
/// The same for two `Integer`. Its result is always an `Integer`.
[[nodiscard]] auto apply(BinaryOperator op, std::int64_t left, std::int64_t right) -> std::expected<std::int64_t, ErrorCode>;

/// Convert a simple value to another simple type.
[[nodiscard]] auto convert(const Value& value, BaseType target) -> std::expected<Value, ErrorCode>;

/// As a script writes it.
[[nodiscard]] auto operatorText(BinaryOperator op) -> std::string_view;
[[nodiscard]] auto operatorText(UnaryOperator op) -> std::string_view;

/// Message for an error of `apply` or `convert`.
[[nodiscard]] auto describe(ErrorCode code) -> std::string;

} // namespace fbide::script

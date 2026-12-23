//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Operators.hpp"
#include <cmath>
using namespace fbide::script;

namespace {

/// FreeBASIC's number for true and false.
auto truth(const bool value) -> std::int64_t {
    return value ? -1 : 0;
}

/// Integer arithmetic wraps around, which only unsigned numbers do in C++.
template<typename Operation>
auto wrapping(const std::int64_t left, const std::int64_t right, const Operation& operation) -> std::int64_t {
    return static_cast<std::int64_t>(operation(static_cast<std::uint64_t>(left), static_cast<std::uint64_t>(right)));
}

template<typename T>
auto compare(const BinaryOperator op, const T& left, const T& right) -> std::optional<bool> {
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
    case BinaryOperator::GreaterEqual:
        return left >= right;
    default:
        return std::nullopt;
    }
}

auto applyToBooleans(const BinaryOperator op, const bool left, const bool right) -> bool {
    switch (op) {
    case BinaryOperator::Equal:
    case BinaryOperator::Eqv:
        return left == right;
    case BinaryOperator::NotEqual:
    case BinaryOperator::Xor:
        return left != right;
    case BinaryOperator::And:
    case BinaryOperator::AndAlso:
        return left && right;
    case BinaryOperator::Or:
    case BinaryOperator::OrElse:
        return left || right;
    case BinaryOperator::Imp:
        return !left || right;
    default:
        return false;
    }
}

auto applyToDoubles(const BinaryOperator op, const double left, const double right) -> double {
    switch (op) {
    case BinaryOperator::Power:
        return std::pow(left, right);
    case BinaryOperator::Multiply:
        return left * right;
    case BinaryOperator::Divide:
        return left / right;
    case BinaryOperator::Add:
        return left + right;
    case BinaryOperator::Subtract:
        return left - right;
    default:
        return 0;
    }
}

auto applyToIntegers(const BinaryOperator op, const std::int64_t left, const std::int64_t right) -> std::expected<std::int64_t, ErrorCode> {
    constexpr std::uint64_t kShiftMask = 63;
    switch (op) {
    case BinaryOperator::Multiply:
        return wrapping(left, right, std::multiplies {});
    case BinaryOperator::Add:
        return wrapping(left, right, std::plus {});
    case BinaryOperator::Subtract:
        return wrapping(left, right, std::minus {});
    case BinaryOperator::IntegerDivide:
    case BinaryOperator::Modulo:
        if (right == 0) {
            return std::unexpected(ErrorCode::DivisionByZero);
        }
        if (right == -1) {
            // The processor fails for the smallest number.
            return op == BinaryOperator::Modulo ? std::int64_t { 0 } : wrapping(0, left, std::minus {});
        }
        return op == BinaryOperator::Modulo ? left % right : left / right;
    case BinaryOperator::ShiftLeft:
        return wrapping(left, right, [](const std::uint64_t value, const std::uint64_t count) { return value << (count & kShiftMask); });
    case BinaryOperator::ShiftRight:
        return left >> (static_cast<std::uint64_t>(right) & kShiftMask);
    case BinaryOperator::And:
        return wrapping(left, right, std::bit_and {});
    case BinaryOperator::Or:
        return wrapping(left, right, std::bit_or {});
    case BinaryOperator::Xor:
        return wrapping(left, right, std::bit_xor {});
    case BinaryOperator::Eqv:
        return wrapping(left, right, [](const std::uint64_t one, const std::uint64_t two) { return ~(one ^ two); });
    case BinaryOperator::Imp:
        return wrapping(left, right, [](const std::uint64_t one, const std::uint64_t two) { return ~one | two; });
    default:
        return std::int64_t { 0 };
    }
}

} // namespace

auto fbide::script::findTypes(const UnaryOperator op, const Type& operand) -> std::optional<OperatorTypes> {
    if (!operand.isNumber()) {
        return std::nullopt;
    }
    if (op == UnaryOperator::Not) {
        const auto type = operand.base == BaseType::Boolean ? BaseType::Boolean : BaseType::Integer;
        return OperatorTypes { .operand = type, .result = type };
    }
    if (operand.base == BaseType::Boolean) {
        return std::nullopt;
    }
    return OperatorTypes { .operand = operand.base, .result = operand.base };
}

auto fbide::script::findTypes(const BinaryOperator op, const Type& left, const Type& right) -> std::optional<OperatorTypes> {
    if (!left.isSimple() || !right.isSimple()) {
        return std::nullopt;
    }
    const auto either = [&](const BaseType type) { return left.base == type || right.base == type; };
    const auto both = [&](const BaseType type) { return left.base == type && right.base == type; };
    const auto common = either(BaseType::Double) ? BaseType::Double : BaseType::Integer;

    if (op == BinaryOperator::Concat) {
        return OperatorTypes { .operand = BaseType::String, .result = BaseType::String };
    }
    if (either(BaseType::String) && !both(BaseType::String)) {
        return std::nullopt;
    }

    switch (op) {
    case BinaryOperator::Add:
        if (both(BaseType::String)) {
            return OperatorTypes { .operand = BaseType::String, .result = BaseType::String };
        }
        [[fallthrough]];
    case BinaryOperator::Multiply:
    case BinaryOperator::Subtract:
        if (either(BaseType::String) || either(BaseType::Boolean)) {
            return std::nullopt;
        }
        return OperatorTypes { .operand = common, .result = common };

    case BinaryOperator::Power:
    case BinaryOperator::Divide:
        if (either(BaseType::String) || either(BaseType::Boolean)) {
            return std::nullopt;
        }
        return OperatorTypes { .operand = BaseType::Double, .result = BaseType::Double };

    case BinaryOperator::IntegerDivide:
    case BinaryOperator::Modulo:
    case BinaryOperator::ShiftLeft:
    case BinaryOperator::ShiftRight:
        if (either(BaseType::String) || either(BaseType::Boolean)) {
            return std::nullopt;
        }
        return OperatorTypes { .operand = BaseType::Integer, .result = BaseType::Integer };

    case BinaryOperator::Equal:
    case BinaryOperator::NotEqual:
        if (both(BaseType::Boolean)) {
            return OperatorTypes { .operand = BaseType::Boolean, .result = BaseType::Boolean };
        }
        return OperatorTypes { .operand = either(BaseType::String) ? BaseType::String : common, .result = BaseType::Integer };

    case BinaryOperator::Less:
    case BinaryOperator::Greater:
    case BinaryOperator::LessEqual:
    case BinaryOperator::GreaterEqual:
        if (either(BaseType::Boolean)) {
            return std::nullopt;
        }
        return OperatorTypes { .operand = either(BaseType::String) ? BaseType::String : common, .result = BaseType::Integer };

    case BinaryOperator::And:
    case BinaryOperator::Or:
    case BinaryOperator::Xor:
    case BinaryOperator::Eqv:
    case BinaryOperator::Imp: {
        if (either(BaseType::String)) {
            return std::nullopt;
        }
        const auto type = both(BaseType::Boolean) ? BaseType::Boolean : BaseType::Integer;
        return OperatorTypes { .operand = type, .result = type };
    }

    case BinaryOperator::AndAlso:
    case BinaryOperator::OrElse:
        if (either(BaseType::String)) {
            return std::nullopt;
        }
        return OperatorTypes { .operand = BaseType::Boolean, .result = both(BaseType::Boolean) ? BaseType::Boolean : BaseType::Integer };

    case BinaryOperator::Concat:
        break;
    }
    return std::nullopt;
}

auto fbide::script::apply(const UnaryOperator op, const Value& operand) -> Value {
    if (op == UnaryOperator::Plus) {
        return operand;
    }
    if (operand.is<bool>()) {
        return !operand.as<bool>();
    }
    if (operand.is<double>()) {
        return -operand.as<double>();
    }
    const auto number = operand.as<std::int64_t>();
    return op == UnaryOperator::Not ? ~number : wrapping(0, number, std::minus {});
}

auto fbide::script::apply(const BinaryOperator op, const Value& left, const Value& right) -> std::expected<Value, ErrorCode> {
    if (left.is<bool>()) {
        return applyToBooleans(op, left.as<bool>(), right.as<bool>());
    }
    if (left.is<std::string>()) {
        if (const auto result = compare(op, left.as<std::string>(), right.as<std::string>())) {
            return truth(*result);
        }
        return left.as<std::string>() + right.as<std::string>();
    }
    if (left.is<double>()) {
        if (const auto result = compare(op, left.as<double>(), right.as<double>())) {
            return truth(*result);
        }
        return applyToDoubles(op, left.as<double>(), right.as<double>());
    }
    return apply(op, left.as<std::int64_t>(), right.as<std::int64_t>());
}

auto fbide::script::apply(const BinaryOperator op, const std::int64_t left, const std::int64_t right) -> std::expected<std::int64_t, ErrorCode> {
    if (const auto result = compare(op, left, right)) {
        return truth(*result);
    }
    return applyToIntegers(op, left, right);
}

auto fbide::script::convert(const Value& value, const BaseType target) -> std::expected<Value, ErrorCode> {
    const auto source = value.type().base;
    if (source == target) {
        return value;
    }
    switch (target) {
    case BaseType::Boolean:
        return source == BaseType::Double ? value.as<double>() != 0 : value.as<std::int64_t>() != 0;
    case BaseType::Integer: {
        if (source == BaseType::Boolean) {
            return truth(value.as<bool>());
        }
        constexpr double kLimit = 9223372036854775808.0; // 2^63
        const auto rounded = std::nearbyint(value.as<double>());
        if (!(rounded >= -kLimit && rounded < kLimit)) {
            return std::unexpected(ErrorCode::NumberOutOfRange);
        }
        return static_cast<std::int64_t>(rounded);
    }
    case BaseType::Double:
        return static_cast<double>(source == BaseType::Boolean ? truth(value.as<bool>()) : value.as<std::int64_t>());
    case BaseType::String:
        return value.toText();
    default:
        return value;
    }
}

auto fbide::script::operatorText(const BinaryOperator op) -> std::string_view {
    switch (op) {
    case BinaryOperator::Power:
        return "^";
    case BinaryOperator::Multiply:
        return "*";
    case BinaryOperator::Divide:
        return "/";
    case BinaryOperator::IntegerDivide:
        return "\\";
    case BinaryOperator::Modulo:
        return "Mod";
    case BinaryOperator::ShiftLeft:
        return "Shl";
    case BinaryOperator::ShiftRight:
        return "Shr";
    case BinaryOperator::Add:
        return "+";
    case BinaryOperator::Subtract:
        return "-";
    case BinaryOperator::Concat:
        return "&";
    case BinaryOperator::Equal:
        return "=";
    case BinaryOperator::NotEqual:
        return "<>";
    case BinaryOperator::Less:
        return "<";
    case BinaryOperator::Greater:
        return ">";
    case BinaryOperator::LessEqual:
        return "<=";
    case BinaryOperator::GreaterEqual:
        return ">=";
    case BinaryOperator::And:
        return "And";
    case BinaryOperator::Or:
        return "Or";
    case BinaryOperator::Xor:
        return "Xor";
    case BinaryOperator::Eqv:
        return "Eqv";
    case BinaryOperator::Imp:
        return "Imp";
    case BinaryOperator::AndAlso:
        return "AndAlso";
    case BinaryOperator::OrElse:
        return "OrElse";
    }
    return "?";
}

auto fbide::script::operatorText(const UnaryOperator op) -> std::string_view {
    switch (op) {
    case UnaryOperator::Negate:
        return "-";
    case UnaryOperator::Plus:
        return "+";
    case UnaryOperator::Not:
        return "Not";
    }
    return "?";
}

auto fbide::script::describe(const ErrorCode code) -> std::string {
    switch (code) {
    case ErrorCode::DivisionByZero:
        return "Integer division by zero";
    case ErrorCode::NumberOutOfRange:
        return "The number doesn't fit into an Integer";
    default:
        return "Error";
    }
}

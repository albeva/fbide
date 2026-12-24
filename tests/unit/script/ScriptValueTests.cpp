//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <clocale>
#include <gtest/gtest.h>
#include "script/Memory.hpp"
#include "script/Operators.hpp"

using namespace fbide::script;

namespace {

constexpr Type kBoolean { .base = BaseType::Boolean };
constexpr Type kInteger { .base = BaseType::Integer };
constexpr Type kDouble { .base = BaseType::Double };
constexpr Type kString { .base = BaseType::String };
constexpr auto kSmallest = std::numeric_limits<std::int64_t>::min();
constexpr auto kLargest = std::numeric_limits<std::int64_t>::max();

auto integer(const std::int64_t left, const BinaryOperator op, const std::int64_t right) -> std::int64_t {
    const auto result = apply(op, Value { left }, Value { right });
    EXPECT_TRUE(result.has_value());
    return result ? result->as<std::int64_t>() : 0;
}

auto toInteger(const double value) -> std::int64_t {
    const auto result = convert(value, BaseType::Integer);
    EXPECT_TRUE(result.has_value()) << value;
    return result->as<std::int64_t>();
}

/// "operand result" of an operator in short form, or "-".
auto types(const BinaryOperator op, const Type& left, const Type& right) -> std::string {
    const auto found = findTypes(op, left, right);
    return found ? Type { .base = found->operand }.name() + " " + Type { .base = found->result }.name() : "-";
}

} // namespace

TEST(ScriptValueTests, DefaultValues) {
    EXPECT_FALSE(Value::defaultOf(kBoolean).as<bool>());
    EXPECT_EQ(Value::defaultOf(kInteger).as<std::int64_t>(), 0);
    EXPECT_EQ(Value::defaultOf(kDouble).as<double>(), 0.0);
    EXPECT_EQ(Value::defaultOf(kString).as<std::string>(), "");
    const auto array = Value::defaultOf(kString.arrayOf());
    EXPECT_EQ(array.as<Array>().lower(), 0);
    EXPECT_EQ(array.as<Array>().upper(), -1);
    EXPECT_EQ(array.type(), kString.arrayOf());
}

TEST(ScriptValueTests, RecordsStartWithTheirFields) {
    const RecordType inner { .name = "Inner", .fields = { Field { .name = "n", .type = kInteger } } };
    const Type innerType { .base = BaseType::Record, .container = Container::None, .record = &inner };
    const RecordType outer {
        .name = "Outer",
        .fields = {
            Field { .name = "one", .type = innerType },
            Field { .name = "list", .type = innerType.arrayOf(), .lower = 1, .upper = 3 },
        },
    };
    auto value = Value::defaultOf({ .base = BaseType::Record, .container = Container::None, .record = &outer });
    const auto& list = value.as<Record>().fields[1].as<Array>();
    EXPECT_EQ(list.lower(), 1);
    EXPECT_EQ(list.upper(), 3);
    EXPECT_EQ(list.element().arrayOf().name(), "Inner()");

    // Copies are independent at every level.
    auto copy = value;
    copy.change<Record>().fields[1].change<Array>().items<Value>()[1].change<Record>().fields[0] = 5;
    EXPECT_EQ(copy.as<Record>().fields[1].as<Array>().items<Value>()[1].as<Record>().fields[0].as<std::int64_t>(), 5);
    EXPECT_EQ(value.as<Record>().fields[1].as<Array>().items<Value>()[1].as<Record>().fields[0].as<std::int64_t>(), 0);
}

TEST(ScriptValueTests, CopiesShareUntilOneChanges) {
    Value value { "a text that is too long to be stored in the string itself" };
    const auto* text = &value.as<std::string>();
    value.change<std::string>() += "!";
    EXPECT_EQ(&value.as<std::string>(), text); // Nobody else has it.

    auto copy = value;
    EXPECT_EQ(&copy.as<std::string>(), text);
    copy.change<std::string>() += "?";
    EXPECT_EQ(&value.as<std::string>(), text);
    EXPECT_NE(&copy.as<std::string>(), text);
    EXPECT_TRUE(value.as<std::string>().ends_with("itself!"));
    EXPECT_TRUE(copy.as<std::string>().ends_with("itself!?"));

    copy = value;
    value = 1;
    EXPECT_EQ(&copy.as<std::string>(), text);
    copy.change<std::string>().clear();
    EXPECT_EQ(&copy.as<std::string>(), text); // The only owner again.

    auto empty = Value::defaultOf(kString);
    empty.change<std::string>() = "x";
    EXPECT_EQ(empty.as<std::string>(), "x");
    EXPECT_EQ(Value::defaultOf(kString).as<std::string>(), "");
}

TEST(ScriptValueTests, ArraysChangeTheirSize) {
    Array array { kInteger };
    ASSERT_TRUE(array.resize(0, 2, false));
    array.set(2, 7);
    ASSERT_TRUE(array.resize(0, 4, true));
    EXPECT_EQ(array.get(2).as<std::int64_t>(), 7);
    EXPECT_EQ(array.get(4).as<std::int64_t>(), 0);
    EXPECT_EQ(array.find(4), 4);
    ASSERT_TRUE(array.resize(5, 6, false));
    EXPECT_EQ(array.find(4), std::nullopt);
    EXPECT_EQ(array.find(7), std::nullopt);
    EXPECT_EQ(array.find(5), 0);
    EXPECT_EQ(array.get(0).as<std::int64_t>(), 0);
    ASSERT_TRUE(array.resize(0, -1, false));
    EXPECT_EQ(array.size(), 0U);
}

TEST(ScriptValueTests, ArraysStoreNumbersWithoutValues) {
    constexpr std::int64_t kCount = 80'000;
    const auto bytesOfEach = [&](const Type& type) {
        Array array { type };
        EXPECT_TRUE(array.resize(1, kCount, false));
        EXPECT_EQ(array.get(5).type(), type);
        const auto isStored = array.valueAt(5) != nullptr;
        EXPECT_EQ(isStored, type == kString);
        const std::vector<Value> values { std::move(array) };
        return static_cast<double>(memoryOf(values)) / static_cast<double>(kCount);
    };
    EXPECT_NEAR(bytesOfEach(kBoolean), 1.0 / 8, 0.01);
    EXPECT_NEAR(bytesOfEach(kInteger), 8, 0.01);
    EXPECT_NEAR(bytesOfEach(kDouble), 8, 0.01);
    EXPECT_NEAR(bytesOfEach(kString), 16, 0.01);

    Array array { kBoolean, std::vector { true, false } };
    array.insert(1, true);
    array.set(0, false);
    EXPECT_EQ(array.upper(), 2);
    EXPECT_FALSE(array.get(0).as<bool>());
    EXPECT_TRUE(array.get(1).as<bool>());
    EXPECT_FALSE(array.get(2).as<bool>());
}

TEST(ScriptValueTests, RefusesWrongBounds) {
    EXPECT_FALSE(checkBounds(kInteger, 0, -2));
    EXPECT_FALSE(checkBounds(kInteger, 5, 3));
    EXPECT_FALSE(checkBounds(kInteger, 0, kLargest));
    EXPECT_FALSE(checkBounds(kInteger, kSmallest, kLargest));
    EXPECT_TRUE(checkBounds(kInteger, 0, kMaxArrayValues - 1));
    EXPECT_FALSE(checkBounds(kInteger, 0, kMaxArrayValues));
    const RecordType heavy { .name = "Heavy", .fields = {}, .weight = 1000 };
    EXPECT_FALSE(checkBounds({ .base = BaseType::Record, .container = Container::None, .record = &heavy }, 0, 20'000));
}

TEST(ScriptValueTests, ConvertsNumbers) {
    EXPECT_EQ(toInteger(0.5), 0);
    EXPECT_EQ(toInteger(1.5), 2);
    EXPECT_EQ(toInteger(2.5), 2);
    EXPECT_EQ(toInteger(-1.5), -2);
    EXPECT_EQ(toInteger(-9223372036854775808.0), kSmallest);
    EXPECT_FALSE(convert(9223372036854775808.0, BaseType::Integer));
    EXPECT_FALSE(convert(std::numeric_limits<double>::quiet_NaN(), BaseType::Integer));
    EXPECT_EQ(convert(true, BaseType::Integer)->as<std::int64_t>(), -1);
    EXPECT_EQ(convert(true, BaseType::Double)->as<double>(), -1.0);
    EXPECT_TRUE(convert(5, BaseType::Boolean)->as<bool>());
    EXPECT_FALSE(convert(0.0, BaseType::Boolean)->as<bool>());
}

TEST(ScriptValueTests, WritesNumbersEqualEverywhere) {
    EXPECT_EQ(doubleToText(0.1 + 0.2), "0.3");
    EXPECT_EQ(doubleToText(1.0 / 3), "0.3333333333333333");
    EXPECT_EQ(doubleToText(1e15), "1000000000000000");
    EXPECT_EQ(doubleToText(1e16), "1e+16");
    EXPECT_EQ(doubleToText(1e-5), "1e-05");
    EXPECT_EQ(doubleToText(123456789.125), "123456789.125");
    EXPECT_EQ(doubleToText(-0.0), "-0");
    EXPECT_EQ(doubleToText(std::numeric_limits<double>::infinity()), "inf");
    EXPECT_EQ(doubleToText(-std::numeric_limits<double>::infinity()), "-inf");
    EXPECT_EQ(doubleToText(std::numeric_limits<double>::quiet_NaN()), "nan");
    // An application can choose a language with a comma.
    const std::string before = std::setlocale(LC_NUMERIC, nullptr);
    if (std::setlocale(LC_NUMERIC, "de-DE") != nullptr || std::setlocale(LC_NUMERIC, "de_DE.UTF-8") != nullptr) {
        EXPECT_EQ(doubleToText(-1.5e-20), "-1.5e-20");
    }
    std::setlocale(LC_NUMERIC, before.c_str());
}

TEST(ScriptValueTests, OperatorsAcceptTypes) {
    using enum BinaryOperator;
    EXPECT_EQ(types(Add, kInteger, kInteger), "Integer Integer");
    EXPECT_EQ(types(Add, kInteger, kDouble), "Double Double");
    EXPECT_EQ(types(Add, kString, kString), "String String");
    EXPECT_EQ(types(Divide, kInteger, kInteger), "Double Double");
    EXPECT_EQ(types(Power, kInteger, kInteger), "Double Double");
    EXPECT_EQ(types(IntegerDivide, kDouble, kDouble), "Integer Integer");
    EXPECT_EQ(types(ShiftLeft, kInteger, kDouble), "Integer Integer");
    EXPECT_EQ(types(Concat, kInteger, kBoolean), "String String");
    EXPECT_EQ(types(Equal, kString, kString), "String Integer");
    EXPECT_EQ(types(Equal, kBoolean, kBoolean), "Boolean Boolean");
    EXPECT_EQ(types(Equal, kBoolean, kInteger), "Integer Integer");
    EXPECT_EQ(types(Less, kInteger, kDouble), "Double Integer");
    EXPECT_EQ(types(And, kBoolean, kBoolean), "Boolean Boolean");
    EXPECT_EQ(types(And, kBoolean, kInteger), "Integer Integer");
    EXPECT_EQ(types(AndAlso, kInteger, kInteger), "Boolean Integer");
    EXPECT_EQ(types(OrElse, kBoolean, kBoolean), "Boolean Boolean");
}

TEST(ScriptValueTests, OperatorsRefuseTypes) {
    using enum BinaryOperator;
    for (const auto op : { Power, Multiply, Divide, IntegerDivide, Modulo, ShiftLeft, ShiftRight, Add, Subtract, Less, Greater, LessEqual, GreaterEqual }) {
        EXPECT_EQ(types(op, kBoolean, kInteger), "-") << operatorText(op);
        EXPECT_EQ(types(op, kDouble, kBoolean), "-") << operatorText(op);
    }
    for (const auto op : { Power, Multiply, Divide, IntegerDivide, Modulo, ShiftLeft, ShiftRight, Subtract, And, Or, Xor, Eqv, Imp, AndAlso, OrElse }) {
        EXPECT_EQ(types(op, kString, kString), "-") << operatorText(op);
    }
    for (const auto op : { Add, Equal, NotEqual, Less, Greater, And, AndAlso }) {
        EXPECT_EQ(types(op, kString, kInteger), "-") << operatorText(op);
    }
    for (const auto op : { Add, Concat, Equal }) {
        EXPECT_EQ(types(op, kInteger.arrayOf(), kInteger.arrayOf()), "-") << operatorText(op);
    }
    EXPECT_FALSE(findTypes(UnaryOperator::Negate, kBoolean));
    EXPECT_FALSE(findTypes(UnaryOperator::Plus, kString));
    EXPECT_FALSE(findTypes(UnaryOperator::Not, kString));
}

TEST(ScriptValueTests, CalculatesWithIntegers) {
    using enum BinaryOperator;
    EXPECT_EQ(integer(kLargest, Add, 1), kSmallest);
    EXPECT_EQ(integer(kSmallest, Subtract, 1), kLargest);
    EXPECT_EQ(integer(-7, IntegerDivide, 2), -3);
    EXPECT_EQ(integer(-7, Modulo, 3), -1);
    EXPECT_EQ(integer(5, Modulo, -3), 2);
    EXPECT_EQ(integer(kSmallest, IntegerDivide, -1), kSmallest);
    EXPECT_EQ(integer(kSmallest, Modulo, -1), 0);
    EXPECT_EQ(integer(1, ShiftLeft, 63), kSmallest);
    EXPECT_EQ(integer(1, ShiftLeft, 64), 1);
    EXPECT_EQ(integer(1, ShiftLeft, -1), kSmallest);
    EXPECT_EQ(integer(-8, ShiftRight, 1), -4);
    EXPECT_EQ(integer(5, Eqv, 3), -7);
    EXPECT_EQ(integer(5, Imp, 3), -5);
    EXPECT_EQ(integer(5, Xor, 3), 6);
    EXPECT_EQ(integer(2, Less, 3), -1);
    EXPECT_EQ(apply(IntegerDivide, 1, 0).error(), ErrorCode::DivisionByZero);
    EXPECT_EQ(apply(Modulo, 1, 0).error(), ErrorCode::DivisionByZero);
}

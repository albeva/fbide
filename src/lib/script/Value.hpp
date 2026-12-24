//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include <expected>
#include "script/Diagnostic.hpp"
#include "script/Shared.hpp"

namespace fbide::script {

struct RecordType;
class Value;

enum class BaseType : std::uint8_t {
    Invalid, ///< After an error. Accepted everywhere, so one mistake is reported once.
    None,    ///< What a `Sub` returns.
    Boolean,
    Integer,
    Double,
    String,
    Record,
    Any, ///< In functions of the host only: a type that each call chooses.
};

/// Whether a type is one value, or many of its base.
enum class Container : std::uint8_t {
    None,
    Array,
    Dictionary, ///< Has texts as its index.
};

/// Type of a value, variable or expression.
struct Type {
    BaseType base = BaseType::Invalid;
    Container container = Container::None;
    const RecordType* record = nullptr; ///< For `BaseType::Record`.

    [[nodiscard]] auto operator==(const Type&) const -> bool = default;
    [[nodiscard]] auto isValid() const -> bool { return base != BaseType::Invalid; }
    [[nodiscard]] constexpr auto isArray() const -> bool { return container == Container::Array; }
    [[nodiscard]] constexpr auto isDictionary() const -> bool { return container == Container::Dictionary; }
    [[nodiscard]] constexpr auto isContainer() const -> bool { return container != Container::None; }
    /// `Boolean`, `Integer`, `Double` or `String`.
    [[nodiscard]] auto isSimple() const -> bool;
    /// `Boolean`, `Integer` or `Double`, which convert to each other.
    [[nodiscard]] auto isNumber() const -> bool { return isSimple() && base != BaseType::String; }
    /// The same base in a container, or without one.
    [[nodiscard]] constexpr auto in(const Container other) const -> Type { return { .base = base, .container = other, .record = record }; }
    /// Type of the elements or entries.
    [[nodiscard]] constexpr auto element() const -> Type { return in(Container::None); }
    [[nodiscard]] constexpr auto arrayOf() const -> Type { return in(Container::Array); }
    [[nodiscard]] constexpr auto dictionaryOf() const -> Type { return in(Container::Dictionary); }
    /// As a script writes it, such as `String`, `Asset()` or `Integer(String)`.
    [[nodiscard]] auto name() const -> std::string;
};

/// Field of a record. The bounds are for arrays.
struct Field {
    std::string name;
    Type type {};
    std::int64_t lower = 0;
    std::int64_t upper = -1;
};

/// A `Type ... End Type` of a script.
struct RecordType {
    std::string name;
    std::vector<Field> fields {};
    std::int64_t weight = 1; ///< Number of values in it and itself, see `kMaxArrayValues`.
    int depth = 1;           ///< Levels of records in it.

    /// Add a field, and count its values and levels.
    void add(Field field);
};

struct Array {
    Type element;
    std::int64_t lower = 0;
    std::vector<Value> items {};

    /// Last index. One less than `lower` when the array is empty.
    [[nodiscard]] auto upper() const -> std::int64_t;
    /// Place of an element in `items`, or nullopt when `index` is outside the bounds.
    [[nodiscard]] auto find(std::int64_t index) const -> std::optional<std::size_t>;
    /// Change the bounds. The elements start over, or keep their value and
    /// place when `preserve` is set.
    [[nodiscard]] auto resize(std::int64_t newLower, std::int64_t newUpper, bool preserve) -> std::expected<void, std::string>;
};

struct Record {
    const RecordType* type = nullptr;
    std::vector<Value> fields;
};

struct Dictionary;

template<typename T>
concept ValueType = std::same_as<T, bool> || std::same_as<T, std::int64_t> || std::same_as<T, double>
                 || std::same_as<T, std::string> || std::same_as<T, Array> || std::same_as<T, Dictionary> || std::same_as<T, Record>;

/// A value while a script runs. Copies are independent, also of what is inside
/// arrays, dictionaries and records. They are cheap, as these and texts are
/// shared until one of the copies changes.
class Value final {
public:
    Value() = default;
    template<ValueType T>
    Value(T value) // NOLINT(*-explicit-constructor, *-explicit-conversions)
    : m_data(std::in_place_type<Held<T>>, std::move(value)) {}
    Value(const char* text) // NOLINT(*-explicit-constructor, *-explicit-conversions)
    : m_data(std::in_place_type<Held<std::string>>, text) {}
    Value(const int number) // NOLINT(*-explicit-constructor, *-explicit-conversions)
    : m_data(std::int64_t { number }) {}

    /// The default value of a type: zero, `False`, empty text, an empty array or
    /// dictionary, or a record of default values.
    [[nodiscard]] static auto defaultOf(const Type& type) -> Value;

    template<ValueType T>
    [[nodiscard]] auto is() const -> bool { return std::holds_alternative<Held<T>>(m_data); }
    /// The value, to look at.
    template<ValueType T>
    [[nodiscard]] auto as() const -> const T& {
        if constexpr (std::is_arithmetic_v<T>) {
            return std::get<T>(m_data);
        } else {
            return std::get<Shared<T>>(m_data).get();
        }
    }
    /// The value, to change it. Other copies stay as they are.
    template<ValueType T>
    [[nodiscard]] auto change() -> T& {
        if constexpr (std::is_arithmetic_v<T>) {
            return std::get<T>(m_data);
        } else {
            return std::get<Shared<T>>(m_data).change();
        }
    }

    /// Where the content of a value is that others can share, or nullptr.
    [[nodiscard]] auto content() const -> const void*;
    /// Whether others share it now, so that a change makes a copy.
    [[nodiscard]] auto isShared() const -> bool;

    [[nodiscard]] auto type() const -> Type;
    /// Text of a simple value, as `Str` and `&` make it.
    [[nodiscard]] auto toText() const -> std::string;
    /// Text of a simple value, as `Print` writes it: with a space for the sign of a number.
    [[nodiscard]] auto toPrintText() const -> std::string;
    /// Text of a simple value, as `Write` writes it: a string gets quotes.
    [[nodiscard]] auto toWriteText() const -> std::string;

private:
    template<typename T>
    using Held = std::conditional_t<std::is_arithmetic_v<T>, T, Shared<T>>;

    std::variant<bool, std::int64_t, double, Shared<std::string>, Shared<Array>, Shared<Dictionary>, Shared<Record>> m_data;
};

/// Values with texts as their index, in the order of the bytes.
struct Dictionary {
    Type element;
    std::map<std::string, Value, std::less<>> entries {};
};

/// Bytes that values use, roughly. What they share counts once.
[[nodiscard]] auto memoryOf(std::span<const Value> values) -> std::size_t;
/// The same for one value without what is in its elements, entries or fields.
[[nodiscard]] auto shallowMemoryOf(const Value& value) -> std::size_t;

/// Most values that an array can have, including those in its records. Finds
/// wrong bounds before they use up the memory.
inline constexpr std::int64_t kMaxArrayValues = 16'000'000;

/// Most levels of records in each other. Values are copied recursively.
inline constexpr int kMaxRecordDepth = 50;

/// Whether an array of `element` can have these bounds. Otherwise the reason.
[[nodiscard]] auto checkBounds(const Type& element, std::int64_t lower, std::int64_t upper) -> std::expected<void, std::string>;

/// Text of a number: 16 digits, always with a dot, equal on every platform.
[[nodiscard]] auto doubleToText(double number) -> std::string;

/// Value of a decimal number. The exponent starts with `e` or `d`.
[[nodiscard]] auto parseDouble(std::string_view text) -> double;

} // namespace fbide::script

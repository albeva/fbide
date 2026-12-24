//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include <cassert>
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
    std::size_t memory = 0;  ///< Bytes of a new record.

    /// Add a field, and count its values, levels and bytes.
    void add(Field field);
};

struct Record {
    const RecordType* type = nullptr;
    std::vector<Value> fields;
};

class Array;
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
    : m_kind(kindOf<T>()) {
        if constexpr (std::is_arithmetic_v<T>) {
            numberOf<T>(m_data) = value;
        } else {
            m_data.box = std::make_unique<Box<T>>(std::move(value)).release();
        }
    }
    Value(const char* text) // NOLINT(*-explicit-constructor, *-explicit-conversions)
    : Value(std::string { text }) {}
    Value(const int number) // NOLINT(*-explicit-constructor, *-explicit-conversions)
    : Value(std::int64_t { number }) {}

    Value(const Value& other) noexcept
    : m_data(other.m_data)
    , m_kind(other.m_kind) {
        if (hasBox()) {
            m_data.box->addOwner();
        }
    }
    Value(Value&& other) noexcept
    : m_data(other.m_data)
    , m_kind(other.m_kind) {
        if (m_kind >= Kind::Text) {
            other.m_data.box = nullptr;
        }
    }
    auto operator=(const Value& other) noexcept -> Value& { return *this = Value { other }; }
    auto operator=(Value&& other) noexcept -> Value& {
        std::swap(m_data, other.m_data);
        std::swap(m_kind, other.m_kind);
        return *this;
    }
    ~Value() {
        if (hasBox() && m_data.box->removeOwner()) {
            freeBox();
        }
    }

    /// The default value of a type: zero, `False`, empty text, an empty array or
    /// dictionary, or a record of default values.
    [[nodiscard]] static auto defaultOf(const Type& type) -> Value;

    template<ValueType T>
    [[nodiscard]] auto is() const -> bool { return m_kind == kindOf<T>(); }
    /// The value, to look at.
    template<ValueType T>
    [[nodiscard]] auto as() const -> const T& {
        assert(is<T>());
        if constexpr (std::is_arithmetic_v<T>) {
            return numberOf<T>(m_data);
        } else {
            return m_data.box == nullptr ? defaultContent<T>() : static_cast<const Box<T>*>(m_data.box)->content;
        }
    }
    /// The value, to change it. Other copies stay as they are.
    template<ValueType T>
    [[nodiscard]] auto change() -> T& {
        assert(is<T>());
        if constexpr (std::is_arithmetic_v<T>) {
            return numberOf<T>(m_data);
        } else {
            if (m_data.box == nullptr || m_data.box->isShared()) {
                *this = Value { T { as<T>() } };
            }
            return static_cast<Box<T>*>(m_data.box)->content;
        }
    }

    /// Where the content of a value is that others can share, or nullptr.
    [[nodiscard]] auto content() const -> const void* { return hasBox() ? m_data.box : nullptr; }
    /// Whether others share it now, so that a change makes a copy.
    [[nodiscard]] auto isShared() const -> bool { return hasBox() && m_data.box->isShared(); }

    [[nodiscard]] auto type() const -> Type;
    /// Text of a simple value, as `Str` and `&` make it.
    [[nodiscard]] auto toText() const -> std::string;
    /// Text of a simple value, as `Print` writes it: with a space for the sign of a number.
    [[nodiscard]] auto toPrintText() const -> std::string;
    /// Text of a simple value, as `Write` writes it: a string gets quotes.
    [[nodiscard]] auto toWriteText() const -> std::string;

private:
    /// A variant would do the same, but takes about 1.5 times as long.
    enum class Kind : std::uint8_t {
        Boolean,
        Integer,
        Double,
        Text, ///< This and all that follow have a box, or none for the default value.
        Array,
        Dictionary,
        Record,
    };
    union Data {
        std::int64_t integer = 0;
        double real;
        bool boolean;
        Counted* box; ///< Owned by all copies together.
    };

    template<ValueType T>
    [[nodiscard]] static consteval auto kindOf() -> Kind {
        constexpr std::array kIsSame { std::same_as<T, bool>, std::same_as<T, std::int64_t>, std::same_as<T, double>, std::same_as<T, std::string>, std::same_as<T, script::Array>, std::same_as<T, script::Dictionary>, std::same_as<T, script::Record> };
        return static_cast<Kind>(std::ranges::find(kIsSame, true) - kIsSame.begin());
    }
    // NOLINTBEGIN(cppcoreguidelines-pro-type-union-access)
    template<typename T>
    [[nodiscard]] static auto numberOf(auto& data) -> auto& {
        if constexpr (std::same_as<T, bool>) {
            return data.boolean;
        } else if constexpr (std::same_as<T, std::int64_t>) {
            return data.integer;
        } else {
            return data.real;
        }
    }
    [[nodiscard]] auto hasBox() const -> bool { return m_kind >= Kind::Text && m_data.box != nullptr; }
    // NOLINTEND(cppcoreguidelines-pro-type-union-access)
    /// Not a variable in `as`, which would look each time whether it is ready.
    template<typename T>
    [[nodiscard]] static auto defaultContent() -> const T& {
        static const T kDefault {};
        return kDefault;
    }
    void freeBox() noexcept;

    Data m_data;
    Kind m_kind = Kind::Boolean;
};

/// Stores numbers and Booleans as they are: an `Integer` takes 8 bytes, and a
/// `Boolean` one bit. Everything else is a `Value`.
class Array final {
public:
    Array() = default;
    /// An empty array.
    explicit Array(const Type& element);
    /// Elements from 0 on. `T` is what `element` needs, see above.
    template<typename T>
    Array(const Type& element, std::vector<T> items)
    : m_element(element)
    , m_items(std::move(items)) {}

    /// Call `action` with the vector of the elements.
    template<typename F>
    auto visit(const F& action) const -> decltype(auto) { return std::visit(action, m_items); }
    template<typename F>
    auto visit(const F& action) -> decltype(auto) { return std::visit(action, m_items); }

    /// Type of the elements.
    [[nodiscard]] auto element() const -> const Type& { return m_element; }
    [[nodiscard]] auto lower() const -> std::int64_t { return m_lower; }
    void setLower(const std::int64_t lower) { m_lower = lower; }
    /// Last index. One less than `lower` when the array is empty.
    [[nodiscard]] auto upper() const -> std::int64_t { return m_lower + static_cast<std::int64_t>(size()) - 1; }
    [[nodiscard]] auto size() const -> std::size_t {
        return visit([](const auto& items) { return items.size(); });
    }
    /// Place of an element, counting from 0, or nullopt when `index` is outside the bounds.
    [[nodiscard]] auto find(const std::int64_t index) const -> std::optional<std::size_t> {
        return index >= m_lower && index <= upper() ? std::optional { static_cast<std::size_t>(index - m_lower) } : std::nullopt;
    }

    [[nodiscard]] auto get(const std::size_t place) const -> Value {
        return visit([&](const auto& items) -> Value { return typename std::remove_cvref_t<decltype(items)>::value_type { items[place] }; });
    }
    void set(const std::size_t place, Value value) {
        visit([&](auto& items) { items[place] = unpack<typename std::remove_cvref_t<decltype(items)>::value_type>(std::move(value)); });
    }
    /// The element itself, or nullptr when it is stored without a `Value`.
    [[nodiscard]] auto valueAt(const std::size_t place) -> Value* {
        auto* items = std::get_if<std::vector<Value>>(&m_items);
        return items == nullptr ? nullptr : &(*items)[place];
    }
    [[nodiscard]] auto valueAt(const std::size_t place) const -> const Value* {
        const auto* items = std::get_if<std::vector<Value>>(&m_items);
        return items == nullptr ? nullptr : &(*items)[place];
    }

    /// Change the bounds. The elements start over, or keep their value and
    /// place when `preserve` is set.
    [[nodiscard]] auto resize(std::int64_t newLower, std::int64_t newUpper, bool preserve) -> std::expected<void, std::string>;
    /// Put an element before the one with this place.
    void insert(std::size_t place, Value value);

    /// The elements when their type is known, see above for `T`.
    template<typename T>
    [[nodiscard]] auto items() const -> const std::vector<T>& { return std::get<std::vector<T>>(m_items); }
    template<typename T>
    [[nodiscard]] auto items() -> std::vector<T>& { return std::get<std::vector<T>>(m_items); }

    /// Bytes that the elements use, without what is in them.
    [[nodiscard]] auto memory() const -> std::size_t { return memoryFor(capacity()); }
    /// Bytes to allocate before the array can have so many elements.
    [[nodiscard]] auto memoryToHold(std::size_t count) const -> std::size_t;

private:
    template<typename T>
    [[nodiscard]] static auto unpack(Value value) -> T {
        if constexpr (std::same_as<T, Value>) {
            return value;
        } else {
            return value.template as<T>();
        }
    }
    [[nodiscard]] auto capacity() const -> std::size_t {
        return visit([](const auto& items) { return items.capacity(); });
    }
    /// The capacity for so many elements. It grows in steps, so that adding one is quick.
    [[nodiscard]] auto capacityFor(std::size_t count) const -> std::size_t;
    [[nodiscard]] auto memoryFor(std::size_t count) const -> std::size_t;

    Type m_element;
    std::int64_t m_lower = 0;
    std::variant<std::vector<Value>, std::vector<std::int64_t>, std::vector<double>, std::vector<bool>> m_items;
};

/// Values with texts as their index, in the order of the bytes.
struct Dictionary {
    Type element;
    std::map<std::string, Value, std::less<>> entries {};
};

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

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Value.hpp"
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>
using namespace fbide::script;

auto Type::isSimple() const -> bool {
    return !isContainer() && (base == BaseType::Boolean || base == BaseType::Integer || base == BaseType::Double || base == BaseType::String);
}

auto Type::name() const -> std::string {
    if (base == BaseType::Any) {
        constexpr std::array<std::string_view, 3> kNames { "a value", "an array", "a dictionary" };
        return std::string { kNames[static_cast<std::size_t>(container)] };
    }
    const auto text = [&]() -> std::string {
        switch (base) {
        case BaseType::Invalid:
        case BaseType::Any:
            return "?";
        case BaseType::None:
            return "nothing";
        case BaseType::Boolean:
            return "Boolean";
        case BaseType::Integer:
            return "Integer";
        case BaseType::Double:
            return "Double";
        case BaseType::String:
            return "String";
        case BaseType::Record:
            return record == nullptr ? "?" : record->name;
        }
        return "?";
    }();
    switch (container) {
    case Container::Array:
        return text + "()";
    case Container::Dictionary:
        return text + "(String)";
    case Container::None:
        break;
    }
    return text;
}

void RecordType::add(Field field) {
    const auto count = field.type.isArray() ? field.upper - field.lower + 1 : 1;
    weight += count * (field.type.record == nullptr ? 1 : field.type.record->weight);
    depth = std::max(depth, field.type.record == nullptr ? 1 : field.type.record->depth + 1);
    fields.push_back(std::move(field));
}

auto Array::upper() const -> std::int64_t {
    return lower + static_cast<std::int64_t>(items.size()) - 1;
}

auto Array::find(const std::int64_t index) const -> std::optional<std::size_t> {
    if (index < lower || index > upper()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(index - lower);
}

auto Array::resize(const std::int64_t newLower, const std::int64_t newUpper, const bool preserve) -> std::expected<void, std::string> {
    if (auto result = checkBounds(element, newLower, newUpper); !result) {
        return result;
    }
    if (!preserve) {
        items.clear();
    }
    lower = newLower;
    items.resize(static_cast<std::size_t>(newUpper - newLower + 1), Value::defaultOf(element));
    return {};
}

auto Value::defaultOf(const Type& type) -> Value {
    if (type.isArray()) {
        return Array { .element = type.element(), .lower = 0, .items = {} };
    }
    if (type.isDictionary()) {
        return Dictionary { .element = type.element() };
    }
    switch (type.base) {
    case BaseType::Boolean:
        return false;
    case BaseType::Double:
        return 0.0;
    case BaseType::String: {
        Value text;
        text.m_data = Shared<std::string> {};
        return text;
    }
    case BaseType::Record: {
        Record record { .type = type.record, .fields = {} };
        record.fields.reserve(type.record->fields.size());
        for (const auto& field : type.record->fields) {
            auto value = defaultOf(field.type);
            if (field.type.isArray()) {
                // The checker has tested the bounds.
                std::ignore = value.change<Array>().resize(field.lower, field.upper, false);
            }
            record.fields.push_back(std::move(value));
        }
        return record;
    }
    case BaseType::Invalid:
    case BaseType::None:
    case BaseType::Any:
    case BaseType::Integer:
        break;
    }
    return std::int64_t { 0 };
}

auto Value::content() const -> const void* {
    return std::visit(
        Visitor {
            []<typename T>(const Shared<T>& content) -> const void* { return &content.get(); },
            [](const auto&) -> const void* { return nullptr; },
        },
        m_data
    );
}

auto Value::isShared() const -> bool {
    return std::visit(
        Visitor {
            []<typename T>(const Shared<T>& content) { return content.isShared(); },
            [](const auto&) { return false; },
        },
        m_data
    );
}

auto Value::type() const -> Type {
    return std::visit(
        Visitor {
            [](const bool) { return Type { .base = BaseType::Boolean }; },
            [](const std::int64_t) { return Type { .base = BaseType::Integer }; },
            [](const double) { return Type { .base = BaseType::Double }; },
            [](const Shared<std::string>&) { return Type { .base = BaseType::String }; },
            [](const Shared<Array>& array) { return array.get().element.arrayOf(); },
            [](const Shared<Dictionary>& dictionary) { return dictionary.get().element.dictionaryOf(); },
            [](const Shared<Record>& record) { return Type { .base = BaseType::Record, .container = Container::None, .record = record.get().type }; },
        },
        m_data
    );
}

auto Value::toText() const -> std::string {
    return std::visit(
        Visitor {
            [](const bool value) -> std::string { return value ? "true" : "false"; },
            [](const std::int64_t value) { return std::to_string(value); },
            [](const double value) { return doubleToText(value); },
            [](const Shared<std::string>& value) { return value.get(); },
            [](const auto&) { return std::string {}; },
        },
        m_data
    );
}

auto Value::toPrintText() const -> std::string {
    auto text = toText();
    if ((is<std::int64_t>() || is<double>()) && !text.starts_with('-')) {
        text.insert(0, 1, ' ');
    }
    return text;
}

auto Value::toWriteText() const -> std::string {
    return is<std::string>() ? '"' + as<std::string>() + '"' : toText();
}

namespace {

/// A node of a map, with its links.
constexpr std::size_t kNodeSize = 32 + sizeof(std::pair<const std::string, Value>);

/// Adds up the memory of values.
class MemoryCounter final {
public:
    void add(const Value& value) {
        if (value.isShared() && !m_known.insert(value.content()).second) {
            return;
        }
        m_bytes += shallowMemoryOf(value);
        if (value.is<Array>()) {
            std::ranges::for_each(value.as<Array>().items, [&](const Value& item) { add(item); });
        } else if (value.is<Dictionary>()) {
            std::ranges::for_each(value.as<Dictionary>().entries | std::views::values, [&](const Value& entry) { add(entry); });
        } else if (value.is<Record>()) {
            std::ranges::for_each(value.as<Record>().fields, [&](const Value& field) { add(field); });
        }
    }
    [[nodiscard]] auto bytes() const -> std::size_t { return m_bytes; }

private:
    std::size_t m_bytes = 0;
    std::unordered_set<const void*> m_known;
};

} // namespace

auto fbide::script::shallowMemoryOf(const Value& value) -> std::size_t {
    if (value.is<std::string>()) {
        return value.as<std::string>().capacity();
    }
    if (value.is<Array>()) {
        return value.as<Array>().items.capacity() * sizeof(Value);
    }
    if (value.is<Dictionary>()) {
        return value.as<Dictionary>().entries.size() * kNodeSize;
    }
    return value.is<Record>() ? value.as<Record>().fields.capacity() * sizeof(Value) : 0;
}

auto fbide::script::memoryOf(const std::span<const Value> values) -> std::size_t {
    MemoryCounter counter;
    std::ranges::for_each(values, [&](const Value& value) { counter.add(value); });
    return values.size_bytes() + counter.bytes();
}

auto fbide::script::checkBounds(const Type& element, const std::int64_t lower, const std::int64_t upper) -> std::expected<void, std::string> {
    const auto bounds = [&] { return std::to_string(lower) + " To " + std::to_string(upper); };
    if (upper < lower) {
        // One less is an empty array, as in `ReDim list(count - 1)`.
        if (lower == std::numeric_limits<std::int64_t>::min() || upper != lower - 1) {
            return std::unexpected("An array can't have the bounds " + bounds());
        }
        return {};
    }
    const auto count = static_cast<std::uint64_t>(upper) - static_cast<std::uint64_t>(lower);
    const auto weight = element.record == nullptr ? 1 : element.record->weight;
    if (count >= static_cast<std::uint64_t>(kMaxArrayValues / weight)) {
        return std::unexpected("An array with the bounds " + bounds() + " is too large");
    }
    return {};
}

auto fbide::script::doubleToText(const double number) -> std::string {
    if (std::isnan(number)) {
        return "nan";
    }
    if (std::isinf(number)) {
        return number < 0 ? "-inf" : "inf";
    }
    // printf follows the C locale, which wxWidgets changes.
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(16) << number;
    return stream.str();
}

auto fbide::script::parseDouble(const std::string_view text) -> double {
    std::string copy { text };
    std::ranges::replace_if(copy, [](const char ch) { return ch == 'd' || ch == 'D'; }, 'e');
    std::istringstream stream { copy };
    stream.imbue(std::locale::classic());
    double number = 0;
    stream >> number;
    if (std::abs(number) == std::numeric_limits<double>::max()) {
        return std::copysign(std::numeric_limits<double>::infinity(), number);
    }
    return number;
}

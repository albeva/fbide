//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Value.hpp"
#include <bit>
#include <cstdio>
#include <locale>
#include <sstream>
using namespace fbide::script;

auto Type::isSimple() const -> bool {
    return !isContainer() && (base == BaseType::Boolean || base == BaseType::Integer || base == BaseType::Double || base == BaseType::String);
}

auto Type::countContainers() const -> std::size_t {
    return (static_cast<std::size_t>(std::bit_width(containers)) + kContainerBits - 1) / kContainerBits;
}

auto Type::index() const -> Type {
    switch (container()) {
    case Container::None:
        return {};
    case Container::Array:
    case Container::IntegerKeys:
        return { .base = BaseType::Integer };
    case Container::BooleanKeys:
        return { .base = BaseType::Boolean };
    case Container::DoubleKeys:
        return { .base = BaseType::Double };
    case Container::StringKeys:
        return { .base = BaseType::String };
    case Container::AnyKeys:
        return { .base = BaseType::Any };
    }
    return {};
}

auto Type::memory() const -> std::size_t {
    if (isArray()) {
        return kBoxMemory<Array>;
    }
    if (isDictionary()) {
        return kBoxMemory<Dictionary>;
    }
    return record == nullptr ? 0 : record->memory;
}

auto fbide::script::keysOf(const Type& key) -> Container {
    constexpr std::array kAll { Container::BooleanKeys, Container::IntegerKeys, Container::DoubleKeys, Container::StringKeys };
    const auto it = std::ranges::find_if(kAll, [&](const Container container) { return Type {}.in(container).index() == key; });
    return it == kAll.end() ? Container::None : *it;
}

auto fbide::script::textOf(const Container container) -> std::string {
    return container == Container::Array ? "()" : "(" + Type {}.in(container).index().name() + ")";
}

auto Type::name() const -> std::string {
    if (base == BaseType::Any && containers == 0) {
        return "a value";
    }
    if (base == BaseType::Any) {
        return isArray() ? "an array" : "a dictionary";
    }
    auto text = [&]() -> std::string {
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
    for (auto type = *this; type.isContainer(); type = type.element()) {
        text += textOf(type.container());
    }
    return text;
}

void RecordType::add(Field field) {
    const auto& type = field.type;
    const auto count = type.isArray() ? field.upper - field.lower + 1 : 1;
    // An array starts with elements. All of them share their first value.
    const auto single = type.isArray() ? type.element() : type;
    if (fields.empty()) {
        memory = kBoxMemory<Record> + kBlockMemory;
    }
    memory += sizeof(Value) + type.memory();
    if (type.isArray() && count > 0) {
        memory += Array { single }.memoryToHold(static_cast<std::size_t>(count)) + single.memory();
    }
    weight += single.isContainer() || single.record == nullptr ? count : count * single.record->weight;
    depth = std::max(depth, 1 + static_cast<int>(type.countContainers()) + (type.record == nullptr ? 0 : type.record->depth));
    fields.push_back(std::move(field));
}

Array::Array(const Type& element)
: m_element(element) {
    if (element.isContainer()) {
        return;
    }
    switch (element.base) {
    case BaseType::Boolean:
        m_items = std::vector<bool> {};
        break;
    case BaseType::Integer:
        m_items = std::vector<std::int64_t> {};
        break;
    case BaseType::Double:
        m_items = std::vector<double> {};
        break;
    default:
        break;
    }
}

auto Array::resize(const std::int64_t newLower, const std::int64_t newUpper, const bool preserve) -> std::expected<void, std::string> {
    if (auto result = checkBounds(m_element, newLower, newUpper); !result) {
        return result;
    }
    const auto count = static_cast<std::size_t>(newUpper - newLower + 1);
    const auto capacity = capacityFor(count);
    m_lower = newLower;
    visit([&]<typename T>(std::vector<T>& items) {
        if (!preserve) {
            items.clear();
        }
        items.reserve(capacity);
        items.resize(count, unpack<T>(Value::defaultOf(m_element)));
    });
    return {};
}

void Array::insert(const std::size_t place, Value value) {
    const auto capacity = capacityFor(size() + 1);
    visit([&]<typename T>(std::vector<T>& items) {
        items.reserve(capacity);
        items.insert(items.begin() + static_cast<std::ptrdiff_t>(place), unpack<T>(std::move(value)));
    });
}

auto Array::capacityFor(const std::size_t count) const -> std::size_t {
    const auto now = capacity();
    return count <= now ? now : std::max(count, now + (now / 2));
}

auto Array::memoryFor(const std::size_t count) const -> std::size_t {
    constexpr std::size_t kBits = 8;
    return visit([&]<typename T>(const std::vector<T>& /* items */) { return std::same_as<T, bool> ? count / kBits : count * sizeof(T); });
}

auto Array::memoryToHold(const std::size_t count) const -> std::size_t {
    return count <= capacity() ? 0 : memoryFor(capacityFor(count)) + kBlockMemory;
}

auto Value::defaultOf(const Type& type) -> Value {
    if (type.isArray()) {
        return Array { type.element() };
    }
    if (type.isDictionary()) {
        return Dictionary { .type = type };
    }
    switch (type.base) {
    case BaseType::Boolean:
        return false;
    case BaseType::Double:
        return 0.0;
    case BaseType::String: {
        Value text;
        text.m_data.box = nullptr; // NOLINT(*-union-access)
        text.m_kind = Kind::Text;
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

void Value::freeBox() noexcept {
    const auto free = [&]<typename T>(std::type_identity<T> /* type */) { const std::unique_ptr<Box<T>> last { static_cast<Box<T>*>(m_data.box) }; }; // NOLINT(*-union-access)
    switch (m_kind) {
    case Kind::Text:
        free(std::type_identity<std::string> {});
        break;
    case Kind::Array:
        free(std::type_identity<script::Array> {});
        break;
    case Kind::Dictionary:
        free(std::type_identity<script::Dictionary> {});
        break;
    case Kind::Record:
        free(std::type_identity<script::Record> {});
        break;
    case Kind::Boolean:
    case Kind::Integer:
    case Kind::Double:
        break;
    }
}

auto Value::type() const -> Type {
    switch (m_kind) {
    case Kind::Boolean:
        return { .base = BaseType::Boolean };
    case Kind::Integer:
        return { .base = BaseType::Integer };
    case Kind::Double:
        return { .base = BaseType::Double };
    case Kind::Text:
        return { .base = BaseType::String };
    case Kind::Array:
        return as<script::Array>().element().arrayOf();
    case Kind::Dictionary:
        return as<script::Dictionary>().type;
    case Kind::Record:
        return { .base = BaseType::Record, .containers = 0, .record = as<script::Record>().type };
    }
    return {};
}

auto Before::operator()(const Value& left, const Value& right) const -> bool {
    if (left.is<std::string>()) {
        return (*this)(left.as<std::string>(), right.as<std::string>());
    }
    if (left.is<std::int64_t>()) {
        return (*this)(left.as<std::int64_t>(), right.as<std::int64_t>());
    }
    return left.is<double>() ? (*this)(left.as<double>(), right.as<double>()) : (*this)(left.as<bool>(), right.as<bool>());
}

auto Value::toText() const -> std::string {
    switch (m_kind) {
    case Kind::Boolean:
        return as<bool>() ? "true" : "false";
    case Kind::Integer:
        return std::to_string(as<std::int64_t>());
    case Kind::Double:
        return doubleToText(as<double>());
    case Kind::Text:
        return as<std::string>();
    case Kind::Array:
    case Kind::Dictionary:
    case Kind::Record:
        break;
    }
    return {};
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
    const auto weight = element.record == nullptr || element.isContainer() ? 1 : element.record->weight;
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
    std::array<char, 64> buffer {};
    const auto size = std::snprintf(buffer.data(), buffer.size(), "%.16g", number); // NOLINT(*-vararg)
    std::string text { buffer.data(), static_cast<std::size_t>(size) };
    // This follows the C locale, which wxWidgets changes. What belongs to no number is its decimal separator.
    const auto isOfNumber = [](const char ch) { return (ch >= '0' && ch <= '9') || ch == '-' || ch == '+' || ch == 'e'; };
    if (const auto it = std::ranges::find_if_not(text, isOfNumber); it != text.end()) {
        text.replace(it, std::find_if(it, text.end(), isOfNumber), 1, '.');
    }
    return text;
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

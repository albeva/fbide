//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Memory.hpp"
using namespace fbide::script;

namespace {

/// Bytes that a text needs outside of its object.
auto memoryOfText(const std::string& text) -> std::size_t {
    static const auto kInside = std::string {}.capacity();
    return text.capacity() > kInside ? text.capacity() + kBlockMemory : 0;
}

/// Bytes of a value without what is in its elements, entries or fields.
auto shallow(const Value& value) -> std::size_t {
    if (value.content() == nullptr) {
        return 0;
    }
    if (value.is<std::string>()) {
        return kBoxMemory<std::string> + memoryOfText(value.as<std::string>());
    }
    if (value.is<Array>()) {
        return kBoxMemory<Array> + kBlockMemory + value.as<Array>().memory();
    }
    if (value.is<Dictionary>()) {
        return kBoxMemory<Dictionary> + (value.as<Dictionary>().entries.size() * kEntryMemory);
    }
    return kBoxMemory<Record> + kBlockMemory + (value.as<Record>().fields.capacity() * sizeof(Value));
}

/// Adds up the memory of values.
class Counter final {
public:
    void add(const Value& value) {
        if (value.isShared() && !m_known.insert(value.content()).second) {
            return;
        }
        m_bytes += shallow(value);
        if (value.is<Array>()) {
            value.as<Array>().visit([&]<typename T>(const std::vector<T>& items) {
                if constexpr (std::same_as<T, Value>) {
                    std::ranges::for_each(items, [&](const Value& item) { add(item); });
                }
            });
        } else if (value.is<Dictionary>()) {
            for (const auto& [key, entry] : value.as<Dictionary>().entries) {
                m_bytes += memoryOfText(key);
                add(entry);
            }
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

auto fbide::script::memoryOf(const std::span<const Value> values) -> std::size_t {
    Counter counter;
    std::ranges::for_each(values, [&](const Value& value) { counter.add(value); });
    return values.size_bytes() + counter.bytes();
}

void Memory::reserveContent(const Value& value) {
    reserve(shallow(value));
}

void Memory::reserveText(const Value& value, const std::size_t added) {
    const auto& text = value.as<std::string>();
    const auto size = text.size() + added;
    if (value.isShared() || size > text.capacity()) {
        reserve(kBoxMemory<std::string> + size + (size / 2)); // As texts grow in advance.
    }
}

void Memory::reserveArray(const Array& array, const std::int64_t lower, const std::int64_t upper) {
    if (upper < lower || !checkBounds(array.element(), lower, upper)) {
        return; // Empty, or an error that comes later.
    }
    const auto count = static_cast<std::size_t>(upper - lower) + 1;
    const auto added = count - std::min(count, array.size());
    const auto* record = array.element().record;
    reserve(array.memoryToHold(count) + (record == nullptr || added == 0 ? 0 : record->memory));
}

void Memory::noteBefore(const std::span<const Value> values) {
    if (m_limit == 0) {
        return;
    }
    m_before.clear();
    std::ranges::transform(values, std::back_inserter(m_before), [](const Value& value) { return Content { .place = value.content(), .bytes = shallow(value) }; });
}

void Memory::noteAfter(const std::span<const Value> values, const Value& result) {
    if (m_limit == 0) {
        return;
    }
    const auto all = [](const Value& value) { return value.content() == nullptr || value.is<std::string>() ? shallow(value) : memoryOf(std::span { &value, 1 }); };
    auto growth = all(result);
    for (std::size_t index = 0; index < values.size(); index++) {
        const auto& before = m_before[index];
        if (values[index].content() != before.place) {
            growth += all(values[index]);
        } else {
            // Changed in place. Counting all elements would take too long, for example to add one.
            growth += std::max(shallow(values[index]), before.bytes) - before.bytes;
        }
    }
    m_grown += growth;
    if (m_grown > m_allowed) {
        count(0);
    }
}

void Memory::count(const std::size_t bytes) {
    constexpr std::size_t kPart = 8;
    const auto used = m_values == nullptr ? 0 : memoryOf(*m_values);
    if (used > m_limit || bytes > m_limit - used) {
        throw OverMemoryLimit {};
    }
    m_grown = bytes;
    m_allowed = bytes + std::max(m_limit - used - bytes, m_limit / kPart);
}

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Environment.hpp"
#include "script/library/CoreParts.hpp"
using namespace fbide::script;

namespace {

template<typename T>
using OrError = std::expected<T, Raised>;

/// What makes `Err` 6, as for an index in the script itself.
auto outOfBounds(const Array& list, const std::int64_t index) -> Raised {
    constexpr std::int64_t kNumber = 6;
    const auto bounds = list.size() == 0 ? std::string { " in an empty array" } : " is outside of the bounds " + std::to_string(list.lower()) + " To " + std::to_string(list.upper());
    return { .message = "Index " + std::to_string(index) + bounds, .number = kNumber };
}

/// Put a value before the element with this place, counting from 0.
auto insertAt(const Call& call, Array& list, const std::size_t place, const Value& value) -> OrError<void> {
    if (list.upper() == std::numeric_limits<std::int64_t>::max()) {
        return std::unexpected(Raised { .message = "The array has the largest index already" });
    }
    if (const auto fits = checkBounds(list.element(), list.lower(), list.upper() + 1); !fits) {
        return std::unexpected(Raised { .message = fits.error() });
    }
    call.reserve(list.memoryToHold(list.size() + 1));
    list.insert(place, value);
    return {};
}

auto insertElement(const Call& call, Array& list, const std::int64_t index, const Value& value) -> OrError<void> {
    const auto place = list.find(index);
    if (!place && index != list.upper() + 1) {
        return std::unexpected(outOfBounds(list, index));
    }
    return insertAt(call, list, place.value_or(list.size()), value);
}

void reverse(Array& list) {
    // Not every library has what the algorithm for ranges needs of `std::vector<bool>`.
    list.visit([](auto& items) { std::reverse(items.begin(), items.end()); }); // NOLINT(modernize-use-ranges)
}

auto removeElement(Array& list, const std::int64_t index) -> OrError<void> {
    const auto place = list.find(index);
    if (!place) {
        return std::unexpected(outOfBounds(list, index));
    }
    list.visit([&](auto& items) { items.erase(items.begin() + static_cast<std::ptrdiff_t>(*place)); });
    return {};
}

template<typename T>
void sort(ArrayEdit<T>& list) {
    std::ranges::stable_sort(list.items(), Before {}, &ArrayEdit<T>::valueOf);
}

/// Sort `keys`, and bring `others` into the same order.
template<typename T>
auto sortWith(ArrayEdit<T>& keys, Array& others) -> OrError<void> {
    if (keys.items().size() != others.size()) {
        return std::unexpected(Raised { .message = "Both arrays need the same number of elements, not " + std::to_string(keys.items().size()) + " and " + std::to_string(others.size()) });
    }
    std::vector<std::size_t> order(others.size());
    std::ranges::copy(std::views::iota(std::size_t { 0 }, order.size()), order.begin());
    std::ranges::stable_sort(order, Before {}, [&](const std::size_t index) -> decltype(auto) { return ArrayEdit<T>::valueOf(keys.items()[index]); });

    const auto rearrange = [&](auto& items) {
        std::remove_cvref_t<decltype(items)> sorted;
        sorted.reserve(items.size());
        for (const auto index : order) {
            sorted.push_back(std::move(items[index]));
        }
        items = std::move(sorted);
    };
    rearrange(keys.items());
    others.visit(rearrange);
    return {};
}

/// Index of the first element with a value, or one less than the lower bound.
template<typename T>
auto find(const ArrayView<T>& list, const T& value) -> std::int64_t {
    const auto values = list.values();
    const auto it = std::ranges::find(values, value);
    return it == values.end() ? list.lower() - 1 : list.lower() + (it - values.begin());
}

/// What works with elements that can be compared.
template<typename T>
void addComparing(Environment& env) {
    env.function("ArrayFind", { "list", "value" }, &find<T>);
    env.function("Contains", { "list", "value" }, [](const ArrayView<T>& list, const T& value) { return find(list, value) >= list.lower(); });
    env.function("ArraySort", { "list" }, &sort<T>);
    env.function("ArraySort", { "keys", "others" }, &sortWith<T>);
}

/// Put all keys into an array. Gives their number.
template<typename T>
auto getKeys(const Call& call, const DictionaryView<T>& dictionary, ArrayEdit<T>& keys) -> std::int64_t {
    const auto& entries = dictionary.entries();
    auto& items = keys.items();
    call.reserve(entries.size() * sizeof(Value));
    items.clear();
    items.reserve(entries.size());
    for (const auto& [key, entry] : entries) {
        if constexpr (std::is_arithmetic_v<T>) {
            items.push_back(key.template as<T>());
        } else {
            items.push_back(key);
        }
    }
    return static_cast<std::int64_t>(items.size());
}

/// What works with dictionaries that have these keys.
template<typename T>
void addKeyed(Environment& env) {
    env.function("KeyExists", { "entries", "key" }, [](const DictionaryView<T>& dictionary, const T& key) { return dictionary.entries().contains(key); });
    env.function("ArrayKeys", { "entries", "keys" }, &getKeys<T>);
}

} // namespace

void fbide::script::addCollections(Environment& environment) {
    auto& env = environment;
    env.function("ArrayLen", { "list" }, [](const Array& list) { return static_cast<std::int64_t>(list.size()); });
    env.function("ArrayAdd", { "list", "value" }, [](const Call& call, Array& list, const Value& value) { return insertAt(call, list, list.size(), value); });
    env.function("ArrayInsert", { "list", "index", "value" }, &insertElement);
    env.function("ArrayRemove", { "list", "index" }, &removeElement);
    env.function("ArrayCopy", { "source", "target" }, [](const Array& source, Array& target) { target = source; });
    env.function("ArrayReverse", { "list" }, &reverse);
    addComparing<std::int64_t>(env);
    addComparing<double>(env);
    addComparing<std::string>(env);

    env.function("ArrayLen", { "entries" }, [](const Dictionary& entries) { return static_cast<std::int64_t>(entries.entries.size()); });
    env.function("ArrayCopy", { "source", "target" }, [](const Dictionary& source, Dictionary& target) { target = source; });
    addKeyed<bool>(env);
    addKeyed<std::int64_t>(env);
    addKeyed<double>(env);
    addKeyed<std::string>(env);
}

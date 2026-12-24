//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "script/Value.hpp"

namespace fbide::script {

/// Bytes that values use, roughly. What they share counts once.
[[nodiscard]] auto memoryOf(std::span<const Value> values) -> std::size_t;

/// Bytes that an entry of a dictionary uses, with the links of the map.
inline constexpr std::size_t kEntryMemory = 32 + sizeof(std::pair<const std::string, Value>) + kBlockMemory;

/// Thrown by `Memory` to stop the script. Only the machine catches it.
struct OverMemoryLimit {};

/**
 * Stops a script when its values need too much memory.
 *
 * Counting all values takes a while. So this adds up what is about to be
 * allocated, and only counts when that alone could be too much. What a script
 * no longer uses isn't known until then.
 */
class Memory final {
public:
    NO_COPY_AND_MOVE(Memory)

    /// A limit of 0 is none.
    explicit Memory(const std::size_t limit)
    : m_limit(limit)
    , m_allowed(limit == 0 ? std::numeric_limits<std::size_t>::max() : limit) {}
    ~Memory() = default;

    /// These are what counts. They have to outlive this.
    void watch(const std::vector<Value>& values) { m_values = &values; }
    [[nodiscard]] auto limit() const -> std::size_t { return m_limit; }

    /// `bytes` are about to be allocated. Throws `OverMemoryLimit` when they are too many.
    void reserve(const std::size_t bytes) {
        m_grown += bytes;
        if (m_grown > m_allowed) {
            count(bytes);
        }
    }
    /// The same for making the text in `value` longer.
    void reserveText(const Value& value, std::size_t added);
    /// The same for changing a value that others share.
    void reserveCopy(const Value& value) {
        if (value.isShared()) {
            reserveContent(value);
        }
    }
    /// The same for an array that gets these bounds.
    void reserveArray(const Array& array, std::int64_t lower, std::int64_t upper);

    /// A function of the host gets these values, and may change them.
    void noteBefore(std::span<const Value> values);
    /// Add up what they and the result of the function use since then.
    void noteAfter(std::span<const Value> values, const Value& result);

private:
    struct Content {
        const void* place;
        std::size_t bytes;
    };

    void reserveContent(const Value& value);
    void count(std::size_t bytes);

    std::size_t m_limit;
    std::size_t m_allowed;   ///< When to count again.
    std::size_t m_grown = 0; ///< Allocated since the last count.
    const std::vector<Value>* m_values = nullptr;
    std::vector<Content> m_before; ///< Of the last `noteBefore`.
};

} // namespace fbide::script

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include <bit>
#include "script/Value.hpp"

/// Numbers, texts and simple values as bytes. These are the same on every platform.
namespace fbide::script {

/// A number that is different for different texts, for all practical purposes.
/// It always stays the same, unlike `std::hash`. (FNV-1a)
[[nodiscard]] constexpr auto hashOf(const std::string_view text) -> std::uint64_t {
    std::uint64_t hash = 0xCBF2'9CE4'8422'2325U;
    for (const auto ch : text) {
        hash ^= static_cast<std::uint8_t>(ch);
        hash *= 0x0000'0100'0000'01B3U;
    }
    return hash;
}

class ByteWriter final {
public:
    void byte(const std::uint8_t value) { m_bytes += static_cast<char>(value); }

    /// Seven bits in each byte, the lowest first. So small numbers need one.
    void number(std::uint64_t value) {
        for (; value > 0x7F; value >>= 7U) {
            byte(static_cast<std::uint8_t>((value & 0x7FU) | 0x80U));
        }
        byte(static_cast<std::uint8_t>(value));
    }

    void text(const std::string_view text) {
        number(text.size());
        m_bytes += text;
    }

    void value(const Value& value) {
        const auto base = value.type().base;
        byte(static_cast<std::uint8_t>(base));
        if (base == BaseType::Boolean) {
            number(value.as<bool>() ? 1 : 0);
        } else if (base == BaseType::Integer) {
            number(std::bit_cast<std::uint64_t>(value.as<std::int64_t>()));
        } else if (base == BaseType::Double) {
            number(std::bit_cast<std::uint64_t>(value.as<double>()));
        } else {
            text(value.as<std::string>());
        }
    }

    [[nodiscard]] auto bytes() const -> const std::string& { return m_bytes; }

private:
    std::string m_bytes;
};

/// Reads what `ByteWriter` wrote. Throws `Damaged` when it can't be that.
class ByteReader final {
public:
    struct Damaged {};

    explicit ByteReader(const std::string_view bytes)
    : m_bytes(bytes) {}

    [[nodiscard]] auto remaining() const -> std::string_view { return m_bytes; }

    [[nodiscard]] auto byte() -> std::uint8_t {
        if (m_bytes.empty()) {
            throw Damaged {};
        }
        const auto result = static_cast<std::uint8_t>(m_bytes.front());
        m_bytes.remove_prefix(1);
        return result;
    }

    template<std::unsigned_integral T>
        requires(sizeof(T) >= sizeof(std::uint32_t))
    [[nodiscard]] auto number() -> T {
        T result = 0;
        for (int shift = 0; shift < std::numeric_limits<T>::digits; shift += 7) {
            const auto next = byte();
            const T bits = next & 0x7FU;
            if ((bits << shift) >> shift != bits) {
                throw Damaged {};
            }
            result |= bits << shift;
            if (next <= 0x7F) {
                return result;
            }
        }
        throw Damaged {};
    }

    /// Number of things that follow. Each needs at least one byte.
    [[nodiscard]] auto count() -> std::size_t {
        const auto result = number<std::size_t>();
        if (result > m_bytes.size()) {
            throw Damaged {};
        }
        return result;
    }

    [[nodiscard]] auto text() -> std::string {
        const auto size = count();
        std::string result { m_bytes.substr(0, size) };
        m_bytes.remove_prefix(size);
        return result;
    }

    [[nodiscard]] auto value() -> Value {
        switch (static_cast<BaseType>(byte())) {
        case BaseType::Boolean:
            return number<std::uint32_t>() != 0;
        case BaseType::Integer:
            return std::bit_cast<std::int64_t>(number<std::uint64_t>());
        case BaseType::Double:
            return std::bit_cast<double>(number<std::uint64_t>());
        case BaseType::String:
            return text();
        default:
            throw Damaged {};
        }
    }

private:
    std::string_view m_bytes;
};

} // namespace fbide::script

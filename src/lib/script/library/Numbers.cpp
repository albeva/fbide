//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/library/Numbers.hpp"
#include "script/Token.hpp"
#include "script/Value.hpp"
using namespace fbide::script;

namespace {

auto withoutLeadingBlanks(std::string_view text) -> std::string_view {
    text.remove_prefix(std::min(text.find_first_not_of(" \t"), text.size()));
    return text;
}

/// Number at the start of a text such as `&HFF`, or nullopt when it starts otherwise.
auto readRadixNumber(const std::string_view text) -> std::optional<std::int64_t> {
    const auto radix = text.size() > 1 && text[0] == '&' ? radixOf(text[1]) : 0;
    if (radix == 0) {
        return std::nullopt;
    }
    std::uint64_t number = 0;
    for (const auto ch : text.substr(2)) {
        const auto digit = digitValue(ch);
        if (digit < 0 || digit >= radix) {
            break;
        }
        number = number * static_cast<std::uint64_t>(radix) + static_cast<std::uint64_t>(digit);
    }
    return static_cast<std::int64_t>(number);
}

} // namespace

auto fbide::script::readDouble(const std::string_view source) -> double {
    const auto text = withoutLeadingBlanks(source);
    if (const auto number = readRadixNumber(text)) {
        return static_cast<double>(*number);
    }
    std::size_t end = 0;
    const auto at = [&](const std::string_view characters) { return end < text.size() && characters.contains(text[end]); };
    const auto skipDigits = [&] {
        const auto start = end;
        while (end < text.size() && isDigit(text[end])) {
            end++;
        }
        return end - start;
    };
    if (at("+-")) {
        end++;
    }
    auto digits = skipDigits();
    if (at(".")) {
        end++;
        digits += skipDigits();
    }
    if (digits == 0) {
        return 0;
    }
    if (const auto mantissa = end; at("eEdD")) {
        end++;
        if (at("+-")) {
            end++;
        }
        if (skipDigits() == 0) {
            end = mantissa;
        }
    }
    return parseDouble(text.substr(0, end));
}

auto fbide::script::readInteger(const std::string_view source) -> std::int64_t {
    auto text = withoutLeadingBlanks(source);
    if (const auto number = readRadixNumber(text)) {
        return *number;
    }
    const auto isNegative = text.starts_with('-');
    if (isNegative || text.starts_with('+')) {
        text.remove_prefix(1);
    }
    constexpr auto kLimit = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    std::uint64_t number = 0;
    for (const auto ch : text) {
        if (!isDigit(ch)) {
            break;
        }
        number = std::min(number * 10 + static_cast<std::uint64_t>(ch - '0'), kLimit + 1);
        if (number > kLimit) {
            return isNegative ? std::numeric_limits<std::int64_t>::min() : std::numeric_limits<std::int64_t>::max();
        }
    }
    const auto result = static_cast<std::int64_t>(number);
    return isNegative ? -result : result;
}

auto fbide::script::readBoolean(const std::string_view text) -> bool {
    return toLower(text) == "true" || readInteger(text) != 0;
}

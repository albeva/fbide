//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/library/Dates.hpp"
#include <chrono>
#include <cmath>
#include "script/Token.hpp"
using namespace fbide::script;

namespace {

constexpr std::chrono::sys_days kFirstDay { std::chrono::year { 1899 } / 12 / 30 };
constexpr std::int64_t kMonthsOfYear = 12;
constexpr std::int64_t kSecondsOfMinute = 60;
constexpr std::int64_t kSecondsOfHour = 60 * kSecondsOfMinute;
constexpr std::int64_t kSecondsOfDay = 24 * kSecondsOfHour;

auto isDigit(const char ch) -> bool {
    return ch >= '0' && ch <= '9';
}

auto isLetter(const char ch) -> bool {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

/// A number or a word in a date or time, and what is before it without spaces.
struct Part {
    std::string separator;
    std::string text; ///< In lower case.
    std::int64_t number = -1;
};

/// Split a text into its parts. The last one has what comes after the others.
auto split(const std::string_view text) -> std::vector<Part> {
    constexpr std::size_t kLongest = 9; // Letters and digits, as in "september".
    constexpr std::int64_t kTen = 10;
    std::vector<Part> parts(1);
    for (std::size_t index = 0; index < text.size();) {
        const auto is = isDigit(text[index]) ? isDigit : isLetter;
        auto end = index;
        while (end < text.size() && end - index <= kLongest && is(text[end])) {
            end++;
        }
        if (end == index) {
            parts.back().separator += text[index] == ' ' ? "" : std::string { text[index] };
            index++;
            continue;
        }
        auto& part = parts.back();
        part.text = toLower(text.substr(index, end - index));
        if (isDigit(text[index])) {
            part.number = 0;
            std::ranges::for_each(part.text, [&](const char digit) { part.number = part.number * kTen + (digit - '0'); });
        }
        parts.emplace_back();
        index = end;
    }
    return parts;
}

/// Number of the month with this name from 1, or 0.
auto findMonth(const std::string_view name) -> std::int64_t {
    const auto it = std::ranges::find_if(kMonths, [&](const std::string_view month) {
        const auto full = toLower(month);
        return name == full || name == full.substr(0, kShortName);
    });
    return it == kMonths.end() ? 0 : it - kMonths.begin() + 1;
}

} // namespace

auto fbide::script::isDate(const double serial) -> bool {
    constexpr double kFirst = -693'593;
    constexpr double kEnd = 2'958'466;
    return serial >= kFirst && serial < kEnd;
}

auto fbide::script::toDateTime(const double serial) -> DateTime {
    constexpr double kTolerance = 1e-4; // Seconds as a part of a day aren't exact.
    const auto seconds = static_cast<std::int64_t>(std::floor(serial * static_cast<double>(kSecondsOfDay) + kTolerance));
    const auto time = std::chrono::sys_seconds { kFirstDay } + std::chrono::seconds { seconds };
    const auto midnight = std::chrono::floor<std::chrono::days>(time);
    const std::chrono::year_month_day date { midnight };
    const std::chrono::hh_mm_ss clock { time - midnight };
    return {
        .year = static_cast<int>(date.year()),
        .month = static_cast<unsigned>(date.month()),
        .day = static_cast<unsigned>(date.day()),
        .weekday = std::chrono::weekday { midnight }.c_encoding(),
        .hour = clock.hours().count(),
        .minute = clock.minutes().count(),
        .second = clock.seconds().count(),
    };
}

auto fbide::script::toDateSerial(const std::int64_t year, const std::int64_t month, const std::int64_t day) -> std::optional<double> {
    constexpr std::int64_t kLargest = 100'000'000; // Keeps the calculation far from overflows.
    if (std::max({ std::abs(year), std::abs(month), std::abs(day) }) > kLargest) {
        return std::nullopt;
    }
    const auto months = year * kMonthsOfYear + month - 1;
    const auto rest = (months % kMonthsOfYear + kMonthsOfYear) % kMonthsOfYear;
    const auto wholeYear = (months - rest) / kMonthsOfYear;
    if (std::abs(wholeYear) > std::int64_t { static_cast<int>(std::chrono::year::max()) }) {
        return std::nullopt;
    }
    const std::chrono::sys_days first { std::chrono::year { static_cast<int>(wholeYear) } / static_cast<int>(rest + 1) / 1 };
    const auto serial = static_cast<double>((first - kFirstDay).count() + day - 1);
    return isDate(serial) ? std::optional { serial } : std::nullopt;
}

auto fbide::script::toDateSerial(const std::tm& time) -> double {
    constexpr int kFirstYear = 1900;
    return toDateSerial(std::int64_t { time.tm_year } + kFirstYear, std::int64_t { time.tm_mon } + 1, time.tm_mday).value_or(0) + toTimeSerial(time.tm_hour, time.tm_min, time.tm_sec);
}

auto fbide::script::toTimeSerial(const std::int64_t hour, const std::int64_t minute, const std::int64_t second) -> double {
    const auto seconds = static_cast<double>(hour) * static_cast<double>(kSecondsOfHour) + static_cast<double>(minute) * static_cast<double>(kSecondsOfMinute) + static_cast<double>(second);
    return seconds / static_cast<double>(kSecondsOfDay);
}

auto fbide::script::daysOfMonth(const std::int64_t year, const std::int64_t month) -> std::int64_t {
    const std::chrono::year_month_day_last last { std::chrono::year { static_cast<int>(year) } / static_cast<int>(month) / std::chrono::last };
    return static_cast<unsigned>(last.day());
}

auto fbide::script::parseDate(const std::string_view text) -> std::optional<double> {
    constexpr std::size_t kParts = 3;
    constexpr std::size_t kYearDigits = 4;
    const auto parts = split(text);
    if (parts.size() != kParts + 1 || !parts.front().separator.empty() || !parts.back().separator.empty()) {
        return std::nullopt;
    }
    // Which part is what.
    std::size_t year = 2;
    std::size_t month = 0;
    std::size_t day = 1;
    const auto& separator = parts[1].separator;
    if (parts[0].number >= 0 && parts[1].number >= 0) {
        if ((separator != "-" && separator != "/") || parts[2].separator != separator) {
            return std::nullopt;
        }
        if (separator == "-" && parts[0].text.size() == kYearDigits) {
            year = 0;
            month = 1;
            day = 2;
        }
    } else {
        if (!separator.empty() || (!parts[2].separator.empty() && parts[2].separator != ",")) {
            return std::nullopt;
        }
        if (parts[0].number >= 0) {
            month = 1;
            day = 0;
        }
    }
    const auto monthNumber = parts[month].number >= 0 ? parts[month].number : findMonth(parts[month].text);
    const auto isShort = [&](const std::size_t part) { return parts[part].number < 0 || parts[part].text.size() <= 2; };
    if (parts[year].text.size() != kYearDigits || parts[year].number < 0 || parts[day].number < 1 || !isShort(day) || !isShort(month)) {
        return std::nullopt;
    }
    if (monthNumber < 1 || monthNumber > kMonthsOfYear || parts[day].number > daysOfMonth(parts[year].number, monthNumber)) {
        return std::nullopt;
    }
    return toDateSerial(parts[year].number, monthNumber, parts[day].number);
}

auto fbide::script::parseTime(const std::string_view text) -> std::optional<double> {
    constexpr std::int64_t kNoon = 12;
    constexpr std::int64_t kMidnight = 24;
    auto parts = split(text);
    if (!parts.back().separator.empty()) {
        return std::nullopt;
    }
    parts.pop_back();
    std::optional<bool> isAfternoon;
    if (!parts.empty() && parts.back().number < 0) {
        const auto& half = parts.back();
        if (!half.separator.empty() || (half.text != "am" && half.text != "a" && half.text != "pm" && half.text != "p")) {
            return std::nullopt;
        }
        isAfternoon = half.text.starts_with('p');
        parts.pop_back();
    }
    if (parts.empty() || parts.size() > 3 || (parts.size() == 1 && !isAfternoon)) {
        return std::nullopt;
    }
    std::array<std::int64_t, 3> numbers {};
    for (std::size_t index = 0; index < parts.size(); index++) {
        const auto isFirst = index == 0;
        const auto& part = parts[index];
        const auto end = isFirst ? kMidnight : kSecondsOfMinute;
        if (part.separator != (isFirst ? "" : ":") || part.text.size() > 2 || part.number < 0 || part.number >= end) {
            return std::nullopt;
        }
        numbers[index] = part.number;
    }
    if (isAfternoon) {
        if (numbers[0] > kNoon) {
            return std::nullopt;
        }
        numbers[0] = numbers[0] % kNoon + (*isAfternoon ? kNoon : 0);
    }
    return toTimeSerial(numbers[0], numbers[1], numbers[2]);
}

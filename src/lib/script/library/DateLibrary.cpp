//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <cmath>
#include "script/Environment.hpp"
#include "script/library/CoreParts.hpp"
#include "script/library/Dates.hpp"
using namespace fbide::script;

namespace {

template<typename T>
using OrError = std::expected<T, std::string>;

constexpr std::int64_t kDaysOfWeek = 7;
constexpr std::int64_t kMonthsOfYear = 12;
constexpr std::int64_t kMonthsOfQuarter = 3;
constexpr std::int64_t kSecondsOfMinute = 60;
constexpr std::int64_t kSecondsOfHour = 60 * kSecondsOfMinute;
constexpr std::int64_t kSecondsOfDay = 24 * kSecondsOfHour;

// Where a week or a year starts, as numbers of a script. 0 is the usual: a week
// starts on Sunday, and the first week has January 1.
constexpr std::int64_t kFirstFourDays = 2;
constexpr std::int64_t kFirstFullWeek = 3;

auto noDate(const double serial) -> std::unexpected<std::string> {
    return std::unexpected(doubleToText(serial) + " isn't a date");
}

auto noInterval(const std::string& interval) -> std::unexpected<std::string> {
    return std::unexpected("There is no interval " + quote(interval) + ". Use yyyy, q, m, y, d, w, ww, h, n or s");
}

/// The day that a week starts with, from Sunday, which is 0.
auto startOfWeek(const std::int64_t firstDay) -> OrError<std::int64_t> {
    if (firstDay < 0 || firstDay > kDaysOfWeek) {
        return std::unexpected("A week can't start with the day " + std::to_string(firstDay) + ". Use fbSunday to fbSaturday");
    }
    return std::max<std::int64_t>(firstDay - 1, 0);
}

/// Division that rounds down, also for negative numbers.
auto divide(const std::int64_t number, const std::int64_t by) -> std::int64_t {
    return number / by - (number % by < 0 ? 1 : 0);
}

/// Day of the week from 0, when it starts with the day `start`.
auto dayInWeek(const std::int64_t weekday, const std::int64_t start) -> std::int64_t {
    return (weekday - start + kDaysOfWeek) % kDaysOfWeek;
}

/// A number from the parts of a date.
template<typename Get>
auto partOf(const Get get) {
    return [get](const double serial) -> OrError<std::int64_t> {
        if (!isDate(serial)) {
            return noDate(serial);
        }
        return std::invoke(get, toDateTime(serial));
    };
}

auto weekday(const double serial, const std::int64_t firstDay) -> OrError<std::int64_t> {
    if (!isDate(serial)) {
        return noDate(serial);
    }
    return startOfWeek(firstDay).transform([&](const std::int64_t start) { return dayInWeek(toDateTime(serial).weekday, start) + 1; });
}

auto dateSerial(const std::int64_t year, const std::int64_t month, const std::int64_t day) -> OrError<double> {
    const auto serial = toDateSerial(year, month, day);
    if (!serial) {
        return std::unexpected("There is no date for year " + std::to_string(year) + ", month " + std::to_string(month) + " and day " + std::to_string(day));
    }
    return *serial;
}

template<typename Parse>
auto readWith(const Parse parse, const char* const what) {
    return [parse, what](const std::string& text) -> OrError<double> {
        const auto serial = parse(text);
        if (!serial) {
            return std::unexpected(quote(text) + " isn't a " + what);
        }
        return *serial;
    };
}

// ---------------------------------------------------------------------------
// Intervals
// ---------------------------------------------------------------------------

auto addMonths(const double serial, const std::int64_t count) -> std::optional<double> {
    const auto date = toDateTime(serial);
    const auto months = date.year * kMonthsOfYear + date.month - 1 + count;
    const auto year = divide(months, kMonthsOfYear);
    const auto month = months - year * kMonthsOfYear + 1;
    if (!toDateSerial(year, month, 1)) {
        return std::nullopt;
    }
    return toDateSerial(year, month, std::min(date.day, daysOfMonth(year, month))).transform([&](const double day) { return day + serial - std::floor(serial); });
}

auto dateAdd(const std::string& interval, const double number, const double serial) -> OrError<double> {
    constexpr double kLargest = 1e12; // More than all seconds that there are dates for.
    if (!isDate(serial)) {
        return noDate(serial);
    }
    if (!(std::abs(number) < kLargest)) {
        return std::unexpected("Can't add " + doubleToText(number) + " to a date");
    }
    const auto count = static_cast<std::int64_t>(number);
    const auto inDays = [&](const std::int64_t parts) { return serial + static_cast<double>(count) / static_cast<double>(parts); };
    std::optional<double> result;
    if (interval == "yyyy") {
        result = addMonths(serial, count * kMonthsOfYear);
    } else if (interval == "q") {
        result = addMonths(serial, count * kMonthsOfQuarter);
    } else if (interval == "m") {
        result = addMonths(serial, count);
    } else if (interval == "y" || interval == "d" || interval == "w") {
        result = inDays(1);
    } else if (interval == "ww") {
        result = serial + static_cast<double>(count * kDaysOfWeek);
    } else if (interval == "h") {
        result = inDays(kSecondsOfDay / kSecondsOfHour);
    } else if (interval == "n") {
        result = inDays(kSecondsOfDay / kSecondsOfMinute);
    } else if (interval == "s") {
        result = inDays(kSecondsOfDay);
    } else {
        return noInterval(interval);
    }
    if (!result || !isDate(*result)) {
        return std::unexpected("Adding " + doubleToText(number) + " to this date gives no date with a year from 1 to 9999");
    }
    return *result;
}

auto dateDiff(const std::string& interval, const double from, const double to, const std::int64_t firstDay, const std::int64_t /* firstWeek */) -> OrError<std::int64_t> {
    if (!isDate(from) || !isDate(to)) {
        return noDate(isDate(from) ? to : from);
    }
    const auto start = startOfWeek(firstDay);
    if (!start) {
        return std::unexpected(start.error());
    }
    const auto first = toDateTime(from);
    const auto last = toDateTime(to);
    const auto difference = [&](const auto& get) { return get(last) - get(first); };
    const auto dayOf = [](const double serial) { return static_cast<std::int64_t>(std::floor(serial)); };
    const auto seconds = std::llround((to - from) * static_cast<double>(kSecondsOfDay));
    if (interval == "yyyy") {
        return difference([](const DateTime& date) { return date.year; });
    }
    if (interval == "q") {
        return difference([](const DateTime& date) { return date.year * kMonthsOfYear / kMonthsOfQuarter + (date.month - 1) / kMonthsOfQuarter; });
    }
    if (interval == "m") {
        return difference([](const DateTime& date) { return date.year * kMonthsOfYear + date.month; });
    }
    if (interval == "y" || interval == "d") {
        return dayOf(to) - dayOf(from);
    }
    if (interval == "w") {
        return (dayOf(to) - dayOf(from)) / kDaysOfWeek;
    }
    if (interval == "ww") {
        // The serial 1 is a Sunday.
        const auto weekNumber = [&](const double serial) { return divide(dayOf(serial) - 1 - *start, kDaysOfWeek); };
        return weekNumber(to) - weekNumber(from);
    }
    if (interval == "h") {
        return divide(seconds, kSecondsOfHour);
    }
    if (interval == "n") {
        return divide(seconds, kSecondsOfMinute);
    }
    if (interval == "s") {
        return seconds;
    }
    return noInterval(interval);
}

/// Number of the week in its year. Days before the first week belong to the last
/// one of the year before.
auto weekOf(const DateTime& date, const std::int64_t start, const std::int64_t firstWeek) -> std::int64_t {
    const auto weekdayOf = [](const double serial) { return toDateTime(serial).weekday; };
    const auto newYear = toDateSerial(date.year, 1, 1).value_or(0);
    const auto dayOfYear = static_cast<std::int64_t>(toDateSerial(date.year, date.month, date.day).value_or(0) - newYear);
    const auto offset = dayInWeek(weekdayOf(newYear), start);
    auto week = (dayOfYear + offset) / kDaysOfWeek + 1;
    constexpr std::int64_t kHalfWeek = 4;
    if ((firstWeek == kFirstFourDays && kDaysOfWeek - offset < kHalfWeek) || (firstWeek == kFirstFullWeek && offset != 0)) {
        week--;
    }
    if (week > 0 || date.year == 1) {
        return week;
    }
    constexpr std::int64_t kDecember = 12;
    constexpr std::int64_t kLastDay = 31;
    return weekOf({ .year = date.year - 1, .month = kDecember, .day = kLastDay }, start, firstWeek);
}

auto datePart(const std::string& interval, const double serial, const std::int64_t firstDay, const std::int64_t firstWeek) -> OrError<std::int64_t> {
    if (!isDate(serial)) {
        return noDate(serial);
    }
    const auto start = startOfWeek(firstDay);
    if (!start) {
        return std::unexpected(start.error());
    }
    if (firstWeek < 0 || firstWeek > kFirstFullWeek) {
        return std::unexpected("There is no first week " + std::to_string(firstWeek) + ". Use fbFirstJan1, fbFirstFourDays or fbFirstFullWeek");
    }
    const auto date = toDateTime(serial);
    if (interval == "yyyy") {
        return date.year;
    }
    if (interval == "q") {
        return (date.month - 1) / kMonthsOfQuarter + 1;
    }
    if (interval == "m") {
        return date.month;
    }
    if (interval == "y") {
        return static_cast<std::int64_t>(std::floor(serial) - toDateSerial(date.year, 1, 1).value_or(0)) + 1;
    }
    if (interval == "d") {
        return date.day;
    }
    if (interval == "w") {
        return dayInWeek(date.weekday, *start) + 1;
    }
    if (interval == "ww") {
        return weekOf(date, *start, firstWeek);
    }
    if (interval == "h") {
        return date.hour;
    }
    if (interval == "n") {
        return date.minute;
    }
    if (interval == "s") {
        return date.second;
    }
    return noInterval(interval);
}

// ---------------------------------------------------------------------------
// Names
// ---------------------------------------------------------------------------

auto shorten(const std::string_view name, const bool isShort) -> std::string {
    return std::string { isShort ? name.substr(0, kShortName) : name };
}

auto monthName(const std::int64_t month, const bool isShort) -> OrError<std::string> {
    if (month < 1 || month > kMonthsOfYear) {
        return std::unexpected("There is no month " + std::to_string(month));
    }
    return shorten(kMonths[static_cast<std::size_t>(month - 1)], isShort);
}

auto weekdayName(const std::int64_t day, const bool isShort, const std::int64_t firstDay) -> OrError<std::string> {
    if (day < 1 || day > kDaysOfWeek) {
        return std::unexpected("There is no day " + std::to_string(day) + " in a week");
    }
    return startOfWeek(firstDay).transform([&](const std::int64_t start) { return shorten(kDays[static_cast<std::size_t>((day - 1 + start) % kDaysOfWeek)], isShort); });
}

} // namespace

void fbide::script::addDates(Environment& environment) {
    auto& env = environment;
    env.constant("fbUseSystem", 0);
    constexpr std::array kNames { "fbSunday", "fbMonday", "fbTuesday", "fbWednesday", "fbThursday", "fbFriday", "fbSaturday" };
    for (std::size_t index = 0; index < kNames.size(); index++) {
        env.constant(kNames[index], static_cast<std::int64_t>(index) + 1);
    }
    env.constant("fbFirstJan1", 1);
    env.constant("fbFirstFourDays", kFirstFourDays);
    env.constant("fbFirstFullWeek", kFirstFullWeek);

    env.function("Year", { "date" }, partOf(&DateTime::year));
    env.function("Month", { "date" }, partOf(&DateTime::month));
    env.function("Day", { "date" }, partOf(&DateTime::day));
    env.function("Hour", { "date" }, partOf(&DateTime::hour));
    env.function("Minute", { "date" }, partOf(&DateTime::minute));
    env.function("Second", { "date" }, partOf(&DateTime::second));
    env.function("Weekday", { "date", { "firstDay", 0 } }, &weekday);

    env.function("DateSerial", { "year", "month", "day" }, &dateSerial);
    env.function("TimeSerial", { "hour", "minute", "second" }, &toTimeSerial);
    env.function("DateValue", { "text" }, readWith(&parseDate, "date"));
    env.function("TimeValue", { "text" }, readWith(&parseTime, "time"));
    env.function("IsDate", { "text" }, [](const std::string& text) -> std::int64_t { return parseDate(text) ? -1 : 0; });

    env.function("DateAdd", { "interval", "number", "date" }, &dateAdd);
    env.function("DateDiff", { "interval", "from", "to", { "firstDay", 0 }, { "firstWeek", 0 } }, &dateDiff);
    env.function("DatePart", { "interval", "date", { "firstDay", 0 }, { "firstWeek", 0 } }, &datePart);
    env.function("MonthName", { "month", { "short", false } }, &monthName);
    env.function("WeekdayName", { "day", { "short", false }, { "firstDay", 0 } }, &weekdayName);
}

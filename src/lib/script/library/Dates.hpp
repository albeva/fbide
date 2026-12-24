//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include <ctime>

/**
 * Dates as FreeBASIC has them: a serial counts the days since 1899-12-30, with
 * the time as a fraction. Nothing here depends on settings of the system.
 */
namespace fbide::script {

inline constexpr std::array<std::string_view, 7> kDays { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
inline constexpr std::array<std::string_view, 12> kMonths { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };
/// Letters of a short name.
inline constexpr std::size_t kShortName = 3;

struct DateTime {
    std::int64_t year = 0;
    std::int64_t month = 1;
    std::int64_t day = 1;
    std::int64_t weekday = 0; ///< From Sunday, which is 0.
    std::int64_t hour = 0;
    std::int64_t minute = 0;
    std::int64_t second = 0;
};

/// Whether a serial is a date with a year from 1 to 9999.
[[nodiscard]] auto isDate(double serial) -> bool;
/// Parts of a serial, for which `isDate` has to be true.
[[nodiscard]] auto toDateTime(double serial) -> DateTime;
/// Serial of a day. Months and days outside of the usual range count from it, so
/// the day 0 is the one before the first. Nullopt when `isDate` would be false.
[[nodiscard]] auto toDateSerial(std::int64_t year, std::int64_t month, std::int64_t day) -> std::optional<double>;
/// Serial of a date with a time, which has to be in local time already.
[[nodiscard]] auto toDateSerial(const std::tm& time) -> double;
[[nodiscard]] auto toTimeSerial(std::int64_t hour, std::int64_t minute, std::int64_t second) -> double;
[[nodiscard]] auto daysOfMonth(std::int64_t year, std::int64_t month) -> std::int64_t;

/// Read `2026-12-23`, `12/23/2026`, `12-23-2026`, `Dec 23, 2026` or `23 December 2026`.
[[nodiscard]] auto parseDate(std::string_view text) -> std::optional<double>;
/// Read `18:05`, `18:05:30`, `6:05 PM` or `6 PM`.
[[nodiscard]] auto parseTime(std::string_view text) -> std::optional<double>;

} // namespace fbide::script

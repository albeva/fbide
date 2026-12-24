//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ScriptTestSupport.hpp"

using namespace fbide::script;
using namespace fbide::script::test;

namespace {

/// What `Print` writes for values, without the line end. The numbers and texts
/// that these tests expect come from FreeBASIC 1.10.1.
auto print(const std::string_view values) -> std::string {
    auto text = run("Print " + std::string { values });
    if (text.ends_with('\n')) {
        text.pop_back();
    }
    return text;
}

/// A date with its time, as text.
auto format(const std::string& date) -> std::string {
    return print("Format(" + date + R"(, "yyyy-mm-dd hh:nn:ss"))");
}

} // namespace

TEST(ScriptDateTests, PartsOfADate) {
    EXPECT_EQ(print("Year(46379); Month(46379); Day(46379); Weekday(46379)"), " 2026 12 23 4");
    EXPECT_EQ(print("Weekday(46379, fbMonday); Weekday(46379, fbWednesday); Weekday(46379, fbThursday)"), " 3 1 7");
    EXPECT_EQ(print("Hour(0.75); Minute(0.51); Second(0.123456)"), " 18 14 46");
    EXPECT_EQ(print("Year(-1); Month(-1); Day(-1)"), " 1899 12 29");
    EXPECT_EQ(print("Hour(-0.25)"), " 18"); // The time of the day before. FreeBASIC gives 6.
}

TEST(ScriptDateTests, DatesFromNumbers) {
    EXPECT_EQ(print("DateSerial(2026, 12, 23); TimeSerial(18, 0, 0)"), " 46379 0.75");
    EXPECT_EQ(format("DateSerial(2026, 13, 1)"), "2027-01-01 00:00:00");
    EXPECT_EQ(format("DateSerial(2026, 3, 0)"), "2026-02-28 00:00:00");
    EXPECT_EQ(format("DateSerial(2024, 2, 30)"), "2024-03-01 00:00:00");
    EXPECT_EQ(format("DateSerial(2026, 1, 1) + TimeSerial(25, 61, 0)"), "2026-01-02 02:01:00");
    EXPECT_EQ(print("DateSerial(12345, 1, 1)"), "error 1: There is no date for year 12345, month 1 and day 1");
    EXPECT_TRUE(print("DateSerial(9223372036854775807, 9223372036854775807, 1)").starts_with("error 1: There is no date"));
}

TEST(ScriptDateTests, DatesFromTexts) {
    for (const auto* const text : { "2026-12-23", "12/23/2026", "12-23-2026", "Dec 23, 2026", "23 December 2026" }) {
        EXPECT_EQ(print("IsDate(\"" + std::string { text } + "\"); DateValue(\"" + text + "\")"), "-1 46379") << text;
    }
    EXPECT_EQ(run(R"(Print DateDiff("d", DateValue("2026-12-23"), DateValue("Jan 2, 2027")))"), " 10\n");
    EXPECT_EQ(run("Print IsDate(\"2026-02-30\")\nPrint DateValue(\"2026-02-30\")"), " 0\nerror 2: '2026-02-30' isn't a date\n");
    for (const auto* const text : { "", "2026", "2026-13-01", "23/12/2026", "12/23/26", "2026-12-23 x", "Foo 1, 2026" }) {
        EXPECT_EQ(print("IsDate(\"" + std::string { text } + "\")"), " 0") << text;
    }
    EXPECT_EQ(run("Print DateDiff(\"d\", DateValue(Date()), Int(Now()))"), " 0\n");
}

TEST(ScriptDateTests, TimesFromTexts) {
    EXPECT_EQ(format(R"(TimeValue("10:00:30"))"), "1899-12-30 10:00:30");
    EXPECT_EQ(format(R"(TimeValue("1:02:03 PM"))"), "1899-12-30 13:02:03");
    EXPECT_EQ(print(R"(TimeValue("12 AM"); TimeValue("12 PM"); TimeValue("6:00"))"), " 0 0.5 0.25");
    EXPECT_EQ(print(R"(TimeValue("24:00"))"), "error 1: '24:00' isn't a time");
    EXPECT_EQ(print(R"(TimeValue("13:00 PM"))"), "error 1: '13:00 PM' isn't a time");
}

TEST(ScriptDateTests, Adding) {
    EXPECT_EQ(run(R"(Print Format(DateAdd("m", 1, DateSerial(2026, 1, 31)), "yyyy-mm-dd"))"), "2026-02-28\n");
    EXPECT_EQ(format(R"(DateAdd("yyyy", 1, DateSerial(2024, 2, 29)))"), "2025-02-28 00:00:00");
    EXPECT_EQ(format(R"(DateAdd("q", -1, DateSerial(2026, 1, 31)))"), "2025-10-31 00:00:00");
    EXPECT_EQ(format(R"(DateAdd("ww", 2, DateSerial(2026, 12, 23)))"), "2027-01-06 00:00:00");
    EXPECT_EQ(format(R"(DateAdd("d", 1.9, DateSerial(2026, 12, 23)))"), "2026-12-24 00:00:00");
    EXPECT_EQ(format(R"(DateAdd("h", -1, DateSerial(2026, 12, 23)))"), "2026-12-22 23:00:00");
    EXPECT_EQ(format(R"(DateAdd("n", 90, DateSerial(2026, 12, 23)))"), "2026-12-23 01:30:00");
    EXPECT_EQ(format(R"(DateAdd("s", 86399, DateSerial(2026, 12, 23)))"), "2026-12-23 23:59:59");
}

TEST(ScriptDateTests, Differences) {
    const auto between = [](const std::string& interval, const std::string& from, const std::string& to) {
        return print("DateDiff(\"" + interval + "\", " + from + ", " + to + ")");
    };
    EXPECT_EQ(between("yyyy", "DateSerial(2025, 12, 31)", "DateSerial(2026, 1, 1)"), " 1");
    EXPECT_EQ(between("q", "DateSerial(2025, 12, 31)", "DateSerial(2026, 4, 1)"), " 2"); // FreeBASIC gives 1.
    EXPECT_EQ(between("m", "DateSerial(2025, 12, 31)", "DateSerial(2026, 4, 1)"), " 4");
    EXPECT_EQ(between("w", "DateSerial(2026, 12, 1)", "DateSerial(2026, 12, 14)"), " 1");
    EXPECT_EQ(between("ww", "DateSerial(2026, 12, 19)", "DateSerial(2026, 12, 20)"), " 1");
    EXPECT_EQ(between("h", "TimeSerial(9, 59, 0)", "TimeSerial(10, 1, 0)"), " 0");
    EXPECT_EQ(between("h", "TimeSerial(10, 0, 0)", "TimeSerial(9, 0, 0)"), "-1");
    EXPECT_EQ(between("n", "TimeSerial(9, 7, 0)", "TimeSerial(9, 9, 0)"), " 2");
    EXPECT_EQ(between("s", "DateSerial(2026, 1, 1)", "DateSerial(2027, 1, 1)"), " 31536000");
    EXPECT_EQ(print(R"(DateDiff("ww", DateSerial(2026, 12, 19), DateSerial(2026, 12, 20), fbMonday))"), " 0");
}

TEST(ScriptDateTests, PartsByInterval) {
    EXPECT_EQ(print(R"(DatePart("yyyy", 46379); DatePart("q", 46379); DatePart("m", 46379); DatePart("y", 46379); DatePart("d", 46379); DatePart("w", 46379); DatePart("ww", 46379))"), " 2026 4 12 357 23 4 52");
    EXPECT_EQ(print(R"(DatePart("h", 0.75); DatePart("n", 0.51); DatePart("s", 0.123456))"), " 18 14 46");
    EXPECT_EQ(print(R"(DatePart("ww", DateSerial(2027, 1, 1), fbMonday, fbFirstFourDays); DatePart("ww", DateSerial(2027, 1, 4), fbMonday, fbFirstFourDays))"), " 53 1");
    EXPECT_EQ(print(R"(DatePart("ww", DateSerial(2027, 1, 1), fbSunday, fbFirstFullWeek); DatePart("ww", DateSerial(2027, 1, 3), fbSunday, fbFirstFullWeek))"), " 52 1");
}

TEST(ScriptDateTests, Names) {
    EXPECT_EQ(print("MonthName(12); MonthName(12, True); WeekdayName(1); WeekdayName(1, True, fbMonday)"), "DecemberDecSundayMon");
}

TEST(ScriptDateTests, WrongArguments) {
    EXPECT_EQ(print("Year(1e300)"), "error 1: 1e+300 isn't a date");
    EXPECT_EQ(print("Weekday(1, 8)"), "error 1: A week can't start with the day 8. Use fbSunday to fbSaturday");
    EXPECT_EQ(print(R"(DateAdd("x", 1, 1))"), "error 1: There is no interval 'x'. Use yyyy, q, m, y, d, w, ww, h, n or s");
    EXPECT_EQ(print(R"(DateAdd("d", 1e15, 1))"), "error 1: Can't add 1000000000000000 to a date");
    EXPECT_EQ(print(R"(DateAdd("yyyy", 9999, 1))"), "error 1: Adding 9999 to this date gives no date with a year from 1 to 9999");
    EXPECT_EQ(print(R"(DateDiff("d", 1, 1e9))"), "error 1: 1000000000 isn't a date");
    EXPECT_EQ(print(R"(DatePart("ww", 1, 0, 4))"), "error 1: There is no first week 4. Use fbFirstJan1, fbFirstFourDays or fbFirstFullWeek");
    EXPECT_EQ(print("MonthName(13)"), "error 1: There is no month 13");
    EXPECT_EQ(print("WeekdayName(0)"), "error 1: There is no day 0 in a week");
}

TEST(ScriptDateTests, ErrorsForHandlers) {
    EXPECT_EQ(run("On Error Goto Failed\nPrint MonthName(13)\nFailed:\nDim n As Integer = Err\nPrint n; MonthName(1); Err"), " 1January 0\n");
}

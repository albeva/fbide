//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <fstream>
#include "ScriptFolderTest.hpp"
#include "script/library/Dates.hpp"
#include "script/library/Format.hpp"

using namespace fbide::script;
using namespace fbide::script::test;

namespace {

/// The text, or the reason after `error: `.
auto format(const double value, const std::string_view mask) -> std::string {
    const auto text = formatNumber(value, mask);
    return text ? *text : "error: " + text.error();
}

constexpr double kInf = std::numeric_limits<double>::infinity();
/// 2026-12-23 09:05:07, which is a Wednesday.
constexpr double kMorning = 46379 + (9 * 3600 + 5 * 60 + 7) / 86400.0;
constexpr double kEvening = kMorning + 0.5;

} // namespace

// ---------------------------------------------------------------------------
// Numbers. The results are those of FreeBASIC 1.10.1, unless noted.
// ---------------------------------------------------------------------------

TEST(ScriptFormatTests, Digits) {
    EXPECT_EQ(format(5, "0"), "5");
    EXPECT_EQ(format(5, "000"), "005");
    EXPECT_EQ(format(1234, "00"), "1234");
    EXPECT_EQ(format(5, "###"), "5");
    EXPECT_EQ(format(0, "#"), "0");
    EXPECT_EQ(format(0.5, "#"), "");
    EXPECT_EQ(format(5, "0.00"), "5.00");
    EXPECT_EQ(format(5, "#.##"), "5.");
    EXPECT_EQ(format(5, "#.#0"), "5.0");
    EXPECT_EQ(format(5.25, "0.0##"), "5.25");
    EXPECT_EQ(format(0.5, "#.##"), ".5");
    EXPECT_EQ(format(0, ".0"), "0.0");
    EXPECT_EQ(format(0.5, ".0"), ".5");
    EXPECT_EQ(format(12.5, ".0"), "12.5");
}

TEST(ScriptFormatTests, Rounding) {
    EXPECT_EQ(format(2.5, "0"), "2");
    EXPECT_EQ(format(3.5, "0"), "3");
    EXPECT_EQ(format(3.51, "0"), "4");
    EXPECT_EQ(format(9.65, "0.0"), "9.6");
    EXPECT_EQ(format(9.651, "0.0"), "9.7");
    EXPECT_EQ(format(2.675, "0.00"), "2.67");
    EXPECT_EQ(format(-2.5, "0"), "-2");
    EXPECT_EQ(format(999.996, "0.00"), "1000.00");
    EXPECT_EQ(format(0.96, "0.0"), "1.0");
    // FreeBASIC has 0.0 and .00 for these.
    EXPECT_EQ(format(0.09, "0.0"), "0.1");
    EXPECT_EQ(format(0.008, ".00"), ".01");
}

TEST(ScriptFormatTests, Sign) {
    EXPECT_EQ(format(-5, "0"), "-5");
    EXPECT_EQ(format(-5, "$0"), "$-5");
    EXPECT_EQ(format(-5, "-$0"), "-$5");
    EXPECT_EQ(format(5, "-$0"), "$5");
    EXPECT_EQ(format(-5, "0-"), "5-");
    EXPECT_EQ(format(5, "+0"), "+5");
    EXPECT_EQ(format(-5, "+0"), "-5");
    EXPECT_EQ(format(0, "+0"), " 0");
    EXPECT_EQ(format(-0.4, "0"), "-0");
    EXPECT_EQ(format(-0.04, "0"), "0");
    EXPECT_EQ(format(-5, "0--0"), "0--5");
    EXPECT_EQ(format(5551234, "(000) 000\\-0000"), "(000) 555-1234");
}

TEST(ScriptFormatTests, Separators) {
    EXPECT_EQ(format(1234567.891, "#,##0.00"), "1,234,567.89");
    EXPECT_EQ(format(-1234, "#,##0"), "-1,234");
    EXPECT_EQ(format(999, "#,##0"), "999");
    EXPECT_EQ(format(5, "000,000"), "000005");
    EXPECT_EQ(format(1234, "000,000"), "001,234");
    // FreeBASIC has 1,2340 and 1,23400.
    EXPECT_EQ(format(1234, "0,"), "1,234");
    EXPECT_EQ(format(1234, "0,0"), "1,234");
    // Leaving out digits.
    EXPECT_EQ(format(1234567, "0,.0"), "1234.6");
    EXPECT_EQ(format(1234567890, "#,##0,,"), "1,235");
    EXPECT_EQ(format(1234567890, "#,##0,."), "1,234,568.");
}

TEST(ScriptFormatTests, Percent) {
    EXPECT_EQ(format(0.256, "0.0%"), "25.6%");
    EXPECT_EQ(format(5, "0%"), "500%");
    EXPECT_EQ(format(5, "%0"), "%500");
    EXPECT_EQ(format(5, "0\\%"), "5%");
    EXPECT_EQ(format(5, "%"), "%");
    EXPECT_EQ(format(0.035, "0%"), "3%");
    EXPECT_EQ(format(1.115, "0%"), "111%");
    EXPECT_EQ(format(1e307, "0%"), "inf");
    EXPECT_EQ(format(5, "0%%"), "error: Can't use the mask '0%%': there can be only one '%'");
}

TEST(ScriptFormatTests, Exponent) {
    EXPECT_EQ(format(1234.5, "0.00E+00"), "1.23E+03");
    EXPECT_EQ(format(1234.5, "0.00E-00"), "1.23E03");
    EXPECT_EQ(format(0.00012, "0.0e+0"), "1.2e-4");
    EXPECT_EQ(format(0.00012, "0.0e-0"), "1.2e-4");
    EXPECT_EQ(format(9.99, "00.0E+0"), "99.9E-1");
    EXPECT_EQ(format(9.996, "0.00E+0"), "1.00E+1");
    EXPECT_EQ(format(0, "0.0E+00"), "0.0E+00");
    EXPECT_EQ(format(5, "0E"), "5E");
    EXPECT_EQ(format(5, "0E+"), "error: Can't use the mask '0E+': an exponent needs digits before and after it");
    EXPECT_EQ(format(5, "E+0"), "error: Can't use the mask 'E+0': an exponent needs digits before and after it");
    EXPECT_EQ(format(5, "0E+0E+0"), "error: Can't use the mask '0E+0E+0': there can be only one exponent");
    EXPECT_EQ(format(5, "0 bytes"), "error: Can't use the mask '0 bytes': after 'e' a '+' or '-' is missing. Write text in quotes");
}

TEST(ScriptFormatTests, Text) {
    EXPECT_EQ(format(5, "0 \"bytes\""), "5 bytes");
    EXPECT_EQ(format(5, "\"0\" 0"), "0 5");
    EXPECT_EQ(format(5, "\\00\\0"), "050");
    EXPECT_EQ(format(5, "0 \"open"), "5 open");
    EXPECT_EQ(format(5, "0\\"), "5");
    EXPECT_EQ(format(5, "0 days"), "5 days");
    EXPECT_EQ(format(5, "0.0.0"), "5.0.0");
    EXPECT_EQ(format(5, "abc"), "abc");
    EXPECT_EQ(format(5, "\"date\""), "date");
}

TEST(ScriptFormatTests, WithoutMask) {
    EXPECT_EQ(format(5, ""), "5");
    EXPECT_EQ(format(0, ""), "0");
    EXPECT_EQ(format(-0.0, ""), "0");
    EXPECT_EQ(format(0.5, ""), ".5");
    EXPECT_EQ(format(-0.004, ""), "-.004");
    EXPECT_EQ(format(1.5e-7, ""), ".00000015");
    EXPECT_EQ(format(1234567.891, ""), "1234567.891");
    EXPECT_EQ(format(1e20, ""), "100000000000000000000"); // FreeBASIC gives an empty text.
}

TEST(ScriptFormatTests, LargeAndStrangeNumbers) {
    EXPECT_EQ(format(1e20, "#,##0"), "100,000,000,000,000,000,000");
    EXPECT_EQ(format(9007199254740993.0, "0"), "9007199254740992");
    EXPECT_EQ(format(1e300, "0").size(), 301U);
    EXPECT_EQ(format(5e-324, "0.0E+0"), "4.9E-324");
    EXPECT_EQ(format(std::numeric_limits<double>::max(), "0.00E+0"), "1.80E+308");
    EXPECT_EQ(format(kInf, "0.00"), "inf");
    EXPECT_EQ(format(-kInf, "yyyy"), "-inf");
}

// ---------------------------------------------------------------------------
// Dates
// ---------------------------------------------------------------------------

TEST(ScriptFormatTests, Dates) {
    EXPECT_EQ(format(kMorning, "yyyy-mm-dd hh:nn:ss"), "2026-12-23 09:05:07");
    EXPECT_EQ(format(kMorning, "d.m.yy"), "23.12.26");
    EXPECT_EQ(format(kMorning, "ddd dddd mmm mmmm"), "Wed Wednesday Dec December");
    EXPECT_EQ(format(kMorning, "dd MMM yyyy"), "23 Dec 2026");
    EXPECT_EQ(format(kMorning, "h:n:s"), "9:5:7");
    EXPECT_EQ(format(kMorning, "yyyymmddhhnnss"), "20261223090507");
    EXPECT_EQ(format(kMorning, "ddddd ttttt"), "12/23/2026 09:05:07"); // In any country, other than FreeBASIC.
}

TEST(ScriptFormatTests, MinutesAfterHours) {
    EXPECT_EQ(format(kMorning, "hh:mm"), "09:05");
    EXPECT_EQ(format(kMorning, "hh:MM"), "09:12");
    EXPECT_EQ(format(kMorning, "hh dd mm"), "09 23 12");
    EXPECT_EQ(format(kMorning, "hh:mm mm"), "09:05 12");
}

TEST(ScriptFormatTests, HalfDays) {
    EXPECT_EQ(format(kMorning, "h:nn AM/PM"), "9:05 AM");
    EXPECT_EQ(format(kEvening, "h:nn AM/PM"), "9:05 PM");
    EXPECT_EQ(format(kEvening, "h:nn a/p"), "9:05 p");
    EXPECT_EQ(format(kEvening, "hh tt"), "09 PM");
    EXPECT_EQ(format(kEvening, "HH tt"), "21 PM");
    EXPECT_EQ(format(46379, "h AM/PM"), "12 AM");
    EXPECT_EQ(format(46379.5, "h Am/Pm"), "12 Pm");
    // FreeBASIC does this.
    EXPECT_EQ(format(kEvening, "AM/PM h"), "PM 21");
    EXPECT_EQ(format(kEvening, ":AM/PM h"), ":PM 9");
}

TEST(ScriptFormatTests, TextInDates) {
    EXPECT_EQ(format(kMorning, "yyyy-mm-dd\\Thh:nn"), "2026-12-23T09:05");
    EXPECT_EQ(format(kMorning, "yyyy \"dd\" mm"), "2026 dd 12");
    EXPECT_EQ(format(kMorning, "yyyyy mmmmm hhh"), "y2026 mDecember h09");
    EXPECT_EQ(format(kMorning, "d, 0.0 E+0 %"), "23, 0.0 E+0 %");
    EXPECT_EQ(format(kMorning, "/yyyy"), "/2026");
}

TEST(ScriptFormatTests, SecondsAreExact) {
    for (int seconds = 0; seconds < 86400; seconds += 7) {
        const auto twoDigits = [](const int number) { return (number < 10 ? "0" : "") + std::to_string(number); };
        ASSERT_EQ(format(46379 + seconds / 86400.0, "hhnnss"), twoDigits(seconds / 3600) + twoDigits(seconds / 60 % 60) + twoDigits(seconds % 60));
    }
}

TEST(ScriptFormatTests, RangeOfDates) {
    EXPECT_EQ(format(0, "yyyy-mm-dd"), "1899-12-30");
    EXPECT_EQ(format(-1.25, "yyyy-mm-dd hh:nn"), "1899-12-28 18:00");
    EXPECT_EQ(format(2958465.5, "yyyy-mm-dd"), "9999-12-31");
    EXPECT_EQ(format(2958466, "yyyy-mm-dd"), "error: 2958466 isn't a date");
    EXPECT_EQ(format(1e18, "yyyy"), "error: 1e+18 isn't a date");
}

TEST(ScriptFormatTests, Serials) {
    std::tm time {};
    time.tm_year = -1;
    time.tm_mon = 11;
    time.tm_mday = 30;
    EXPECT_EQ(toDateSerial(time), 0);
    time.tm_year = 126;
    time.tm_mday = 23;
    time.tm_hour = 9;
    time.tm_min = 5;
    time.tm_sec = 7;
    EXPECT_EQ(toDateSerial(time), kMorning);
}

// ---------------------------------------------------------------------------
// In scripts
// ---------------------------------------------------------------------------

class ScriptDateFormatTests : public ScriptFolderTest {};

TEST_F(ScriptDateFormatTests, Format) {
    EXPECT_EQ(run("Print Format(1234567.891, \"#,##0.00\"); \"|\"; Format(5, \"000\"); \"|\"; Format(0.256, \"0.0%\"); \"|\"; Format(2)"), "1,234,567.89|005|25.6%|2\n");
    EXPECT_EQ(run("Print Format(5, \"0 bytes\")"), "error 1: Can't use the mask '0 bytes': after 'e' a '+' or '-' is missing. Write text in quotes\n");
}

TEST_F(ScriptDateFormatTests, Now) {
    // The clock can go on between the calls.
    EXPECT_EQ(run("Dim before As String\nDim after As String\nDim shown As String\nDo\nbefore = Date & \" \" & Time\nshown = Format(Now, \"mm-dd-yyyy hh:nn:ss\")\nafter = Date & \" \" & Time\nLoop Until before = after\nPrint shown = before"), "-1\n");
}

TEST_F(ScriptDateFormatTests, FileDateTime) {
    write("old.txt", "a");
    write("new.txt", "b");
    const auto now = std::filesystem::file_time_type::clock::now();
    std::filesystem::last_write_time(m_folder / "old.txt", now - std::chrono::hours { 36 });
    EXPECT_EQ(run("Dim days As Double = FileDateTime(\"new.txt\") - FileDateTime(\"old.txt\")\nPrint days > 34 / 24; days < 38 / 24; Abs(Now - FileDateTime(\"new.txt\")) < 1 / 1440"), "-1-1-1\n");
    EXPECT_EQ(run("Print FileDateTime(\"none.txt\"); FileDateTime(\"none/\"); FileDateTime(\".\") > 40000"), " 0 0-1\n");
}

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <regex>
#include "ScriptTestSupport.hpp"
#include "script/library/System.hpp"

using namespace fbide::script;
using namespace fbide::script::test;

namespace {

/// What `Print` writes for values, without the line end.
auto print(const std::string_view values) -> std::string {
    auto text = run("Print " + std::string { values });
    if (text.ends_with('\n')) {
        text.pop_back();
    }
    return text;
}

} // namespace

TEST(ScriptLibraryTests, PartsOfTexts) {
    EXPECT_EQ(print(R"(Mid("hello", 2, 3); "|"; Mid("hello", 9); "|"; Left("ab", 5))"), "ell||ab");
    EXPECT_EQ(print(R"(Mid("abc", 1); "|"; Mid("abc", 4); "|"; Mid("abc", 2, 0); "|"; Mid("abc", 2, -1); "|"; Mid("abc", 0); "|"; Mid("abc", -1, 2))"), "abc|||bc||");
    EXPECT_EQ(print(R"(Left("abc", 2); "|"; Left("abc", 0); "|"; Left("abc", -1); "|"; Right("abc", 2); "|"; Right("abc", 9); "|"; Right("abc", -1))"), "ab|||bc|abc|");
    EXPECT_EQ(print(R"(Len(""); Len("abc"))"), " 0 3");
}

TEST(ScriptLibraryTests, Searching) {
    EXPECT_EQ(print(R"(InStr("hello", "l"); InStr("hello", "z"); InStrRev("hello", "l"))"), " 3 0 4");
    EXPECT_EQ(print(R"(InStr(0, "abc", "a"); InStr(-1, "abc", "a"); InStr(9, "abc", "a"); InStr(3, "abcabc", "abc"); InStr("abc", ""); InStr("", "a"))"), " 0 0 0 4 0 0");
    EXPECT_EQ(print(R"(InStrRev("abcabc", "abc", 4); InStrRev("abcabc", "abc", 3); InStrRev("abc", ""); InStrRev("abc", "a", 0); InStrRev("abc", "a", -1); InStrRev("abc", "a", 9))"), " 4 1 0 0 1 0");
}

TEST(ScriptLibraryTests, ChangingTexts) {
    EXPECT_EQ(print(R"(LCase("AbC1"); UCase("aBc1"))"), "abc1ABC1");
    EXPECT_EQ(print(R"("["; Trim("  a b "); "]["; LTrim("  a "); "]["; RTrim(" a  "); "]")"), "[a b][a ][ a]");
    EXPECT_EQ(print(R"(Trim("ababxab", "ab"); "|"; LTrim("ababxab", "ab"); "|"; RTrim("ababxab", "ab"); "|"; Trim("aaa", "a"); "|"; Trim("abc", ""); "|"; Len(Trim(!"\ta ")))"), "x|xab|ababx||abc| 2");
    EXPECT_EQ(print(R"("["; Space(2); "]["; Space(-1); "]["; String(3, "ab"); "]["; String(3, 65); "]["; String(3, ""); "]["; String(-1, "a"); "]")"), "[  ][][aaa][AAA][][]");
    EXPECT_EQ(print(R"(Chr(65); Chr(72, 105); Chr(97, 98, 99); Asc("a"); Asc("abc", 2); Asc("abc", 9); Asc(""); Asc("abc", 0))"), "AHiabc 97 98 0 0 0");
    EXPECT_EQ(print("Chr(256)"), "error 1: A character code has to be between 0 and 255, not 256");
    EXPECT_EQ(print("Asc(Chr(255))"), " 255");
    EXPECT_TRUE(print("Space(9999999999999)").starts_with("error 1: A text with the length")) << print("Space(9999999999999)");
}

TEST(ScriptLibraryTests, AdditionalTextFunctions) {
    const auto split = [](const std::string& text, const std::string& separator) {
        return run("Dim p(5) As String : Print Split(\"" + text + "\", \"" + separator + "\", p()); LBound(p); UBound(p); \"[\"; Join(p(), \"|\"); \"]\"");
    };
    EXPECT_EQ(split("a,b,,c", ","), " 4 0 3[a|b||c]\n");
    EXPECT_EQ(split("", ","), " 1 0 0[]\n");
    EXPECT_EQ(split("a,", ","), " 2 0 1[a|]\n");
    EXPECT_EQ(split("abc", ""), " 1 0 0[abc]\n");
    EXPECT_EQ(run("Dim p(1 To 2) As String : Split \"a,b,c\", \",\", p() : Print LBound(p); UBound(p); p(3)"), " 1 3c\n"); // Keeps the lower bound.
    EXPECT_TRUE(run("Dim s As String = Space(100000)\ns = Replace(s, \" \", s)").ends_with(" is too large\n"));            // Not ten billion characters.
    EXPECT_EQ(print(R"(Replace("abc", "", "x"); Replace("aaa", "a", "aa"); Replace("a/b/c", "/", "\"); Replace("", "a", "b"))"), "abcaaaaaaa\\b\\c");
    EXPECT_EQ(print(R"(StartsWith("abc", "ab"); StartsWith("abc", "AB"); EndsWith("abc", "bc"); EndsWith("abc", ""); Contains("abc", "b"); Contains("abc", "x"))"), "truefalsetruetruetruefalse");
    EXPECT_EQ(run("Dim a() As String : Print \"[\"; Join(a(), \",\"); \"]\""), "[]\n");
}

TEST(ScriptLibraryTests, TextToNumber) {
    EXPECT_EQ(print(R"(Val("12abc"); Val("abc"); Val("&HFF"))"), " 12 0 255");
    EXPECT_EQ(print(R"(Val(" 12"); Val("1.5.2"); Val("&B101"); Val("&O17"); Val("-"); Val("1d3"); Val(""); Val("-1.5e-2x"); Val("2e"); Val(".5"))"), " 12 1.5 5 15 0 1000 0-0.015 2 0.5");
    EXPECT_EQ(print(R"(ValInt("12.7"); ValLng("&HFF"); ValLng("abc"); ValInt("-5x"); ValInt("99999999999999999999"); ValInt("-99999999999999999999"))"), " 12 255 0-5 9223372036854775807-9223372036854775808");
    EXPECT_EQ(print(R"(CInt("12.7"); CInt("1e3"); CInt("&HFF"); CDbl("&HFF"); CDbl("1.5"); CInt(2.5); CInt(True); CDbl(3))"), " 12 1 255 255 1.5 2-1 3");
    EXPECT_EQ(print(R"(CBool("true"); CBool("1"); CBool("TRUE"); CBool("abc"); CBool("0"); CBool(5); CBool(0.5))"), "truetruetruefalsefalsetruetrue");
}

TEST(ScriptLibraryTests, NumberToText) {
    EXPECT_EQ(print(R"(Str(5); Str(-1.5); Str(True); Str("a"))"), "5-1.5truea");
    EXPECT_EQ(print(R"(Hex(-1); "|"; Hex(255, 1); "|"; Hex(255, 4); "|"; Hex(255, 0); "|"; Bin(5, 8); "|"; Oct(64, 2); "|"; Oct(64); "|"; Bin(0))"), "FFFFFFFFFFFFFFFF|F|00FF|FF|00000101|00|100|0");
}

TEST(ScriptLibraryTests, Maths) {
    EXPECT_EQ(print("Abs(-5); Abs(-1.5); Sgn(-3); Sgn(0); Sgn(2.5); Int(-2.7); Fix(-2.7); Int(5); Sqr(2.25)"), " 5 1.5-1 0 1-3-2 5 1.5");
    EXPECT_EQ(print("Sqr(-1)"), " nan");
    EXPECT_EQ(print("7 \\ Abs(-2)"), " 3");
}

TEST(ScriptLibraryTests, MoreMaths) {
    EXPECT_EQ(print("Frac(2.75); Frac(-2.75); Sin(0); Cos(0); Tan(0); Atn(0); Exp(0); Log(1); Asin(0); Acos(1); Atan2(0, 1)"), " 0.75-0.75 0 1 0 0 1 0 0 0 0");
    EXPECT_EQ(print("Atn(1) * 4; Exp(1); Sin(0.5); Log(10)"), " 3.141592653589793 2.718281828459045 0.479425538604203 2.302585092994046");
    EXPECT_EQ(print("Min(3, 2.5); Max(1, 2); Min(-1, 1); Max(0.5, 1)"), " 2.5 2-1 1");
    EXPECT_EQ(print("5 \\ Max(1, 2)"), " 2"); // Two integers give one.
    EXPECT_EQ(print("Max(9007199254740993, 1)"), " 9007199254740993");
}

TEST(ScriptLibraryTests, RandomNumbers) {
    // FreeBASIC 1.10.1 prints these.
    EXPECT_EQ(run("Print Rnd(); Rnd(); Rnd()"), " 0.3300995409954339 0.3290384791325778 0.5324827746953815\n");
    EXPECT_EQ(run("Randomize 5 : Print Rnd()"), " 0.7433072300627828\n");
    EXPECT_EQ(run("Randomize 1 : Print Rnd() : Randomize 1e10 : Print Rnd() : Randomize 5.9 : Print Rnd()"), " 0.4741081390529871\n 0.8504843341652304\n 0.7433072300627828\n");
    EXPECT_EQ(run("Dim a As Double = Rnd() : Print Rnd(0) = a; Rnd(1) = a"), "-1 0\n"); // `Rnd(0)` repeats the last one.
    EXPECT_NE(run("Randomize : Print Rnd()"), run("Randomize : Print Rnd()"));
    EXPECT_EQ(run("Dim isWrong As Boolean\nFor i As Integer = 1 To 10000\nDim r As Double = Rnd()\nIf r < 0 OrElse r >= 1 Then isWrong = True\nNext\nPrint isWrong"), "false\n");
}

TEST(ScriptLibraryTests, AnyOfSeveralCharacters) {
    EXPECT_EQ(run("Print \"[\" & Trim(!\"\\r\\n x \\t\\n\", Any !\" \\t\\r\\n\") & \"]\""), "[x]\n");
    EXPECT_EQ(print(R"("["; LTrim("abcab", Any "ba"); "]["; RTrim("abcab", Any "ba"); "]["; Trim("abab", Any "ab"); "]["; Trim("abc", Any ""); "]")"), "[cab][abc][][abc]");
    EXPECT_EQ(print(R"(InStr("abcdef", Any "xec"); InStr(4, "abcabc", Any "ab"); InStr("abc", Any ""); InStr("abc", Any "x"); InStr(9, "abc", Any "a"))"), " 3 4 0 0 0");
    EXPECT_EQ(print(R"(InStrRev("abcabc", Any "ab"); InStrRev("abcabc", Any "ab", 3); InStrRev("abc", Any ""))"), " 5 2 0");
    EXPECT_EQ(check("Print Len(Any \"x\")"), "1,15: 'Any' can't be used here\n");
}

TEST(ScriptLibraryTests, KeepingTheLength) {
    EXPECT_EQ(run("Dim s As String = \"abcd\"\nLSet s, \"xy\" : Print \"[\"; s; \"]\";\nRSet s, \"xy\" : Print \"[\"; s; \"]\";\nLSet s, \"123456\" : Print \"[\"; s; \"]\";\nRSet s, \"123456\" : Print \"[\"; s; \"]\""), "[xy  ][  xy][1234][1234]\n");
}

TEST(ScriptLibraryTests, System) {
    EXPECT_TRUE(std::regex_match(print("Date"), std::regex { R"(\d\d-\d\d-\d{4})" })) << print("Date");
    EXPECT_TRUE(std::regex_match(print("Time"), std::regex { R"(\d\d:\d\d:\d\d)" })) << print("Time");
    EXPECT_EQ(run("Dim t As Double = Timer : Print Timer >= t; Timer - t < 5"), "-1-1\n");
    EXPECT_NE(print("Environ(\"PATH\")"), "");
    EXPECT_EQ(print("\"[\"; Environ(\"FBIDE_NOT_SET\"); Environ(\"\"); \"]\""), "[]");
    EXPECT_EQ(run("SetEnviron \"FBIDE_TEST=a=b\" : Print Environ(\"FBIDE_TEST\") : SetEnviron \"FBIDE_TEST=\" : Print \"[\"; Environ(\"FBIDE_TEST\"); \"]\""), "a=b\n[]\n");
    EXPECT_EQ(run("Print SetEnviron(\"novalue\"); SetEnviron(\"=x\")\nSetEnviron \"novalue\""), "-1-1\nerror 2: Can't set the variable 'novalue': write it as 'NAME=value'\n");
    EXPECT_EQ(environmentVariable("FBIDE_TEST"), ""); // The process keeps its own.
    EXPECT_EQ(run("Dim t As Double = Timer : Sleep 60 : Sleep 0, 1 : Sleep -5 : Print Timer - t >= 0.05"), "-1\n");
#if defined(_WIN32)
    EXPECT_EQ(print("OsName"), "windows");
#elif defined(__APPLE__)
    EXPECT_EQ(print("OsName"), "macos");
#else
    EXPECT_EQ(print("OsName"), "linux");
#endif
}

TEST(ScriptLibraryTests, Fail) {
    EXPECT_EQ(run("Print 1\n\n\nFail \"no assets found\"\nPrint 2"), " 1\nerror 4: no assets found\n");
}

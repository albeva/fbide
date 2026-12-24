//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <array>
#include <chrono>
#include <clocale>
#include <future>
#include <thread>
#include "ScriptTestSupport.hpp"

using namespace fbide::script;
using namespace fbide::script::test;

namespace {

/// Code of the error that stopped a script.
auto runCode(const std::string_view source) -> std::optional<ErrorCode> {
    const auto outcome = runScript(source);
    return outcome.result.error ? std::optional { outcome.result.error->code } : std::nullopt;
}

} // namespace

// ---------------------------------------------------------------------------
// Expressions and Print
// ---------------------------------------------------------------------------

TEST(ScriptRunTests, SharedSyntax) {
    EXPECT_EQ(run("Print CInt(0.5); CInt(1.5); CInt(2.5)"), " 0 2 2\n");
    EXPECT_EQ(run("Print -2^2; 2^3^2; 7 Mod 3*2; 1+2 & 3+4"), "-4 64 137\n");
    EXPECT_EQ(run("Print 1 = 1; 1 = 2; True <> False"), "-1 0true\n");
    EXPECT_EQ(run("Print 1 + _ ' first\n2 /' a /' b '/ c '/ : Print 4"), " 3\n 4\n");
    EXPECT_EQ(run("Print 9223372036854775807"), " 9223372036854775807\n");
    EXPECT_EQ(run("Print Len(\"\u00f5\")"), " 2\n");
    EXPECT_EQ(run("Print !\"a\\tb\\\\ \\65\\&h42 \\u00e9\"; \"c\"\"d\""), "a\tb\\ AB \u00e9c\"d\n");
}

TEST(ScriptRunTests, Conversions) {
    EXPECT_EQ(run("Print 5 & \"x\" & 1.5 & True"), "5x1.5true\n");
    EXPECT_EQ(run("If 5 Then Print \"yes\""), "yes\n");
    EXPECT_EQ(run("Dim d As Double = 2.5 : Dim n As Integer = d : Print n : n = 3.5 : Print n"), " 2\n 4\n");
    EXPECT_EQ(run("Dim b As Boolean = 7 : Dim n As Integer = b : Print b; n; True = 5; True = -1"), "true-1 0-1\n");
    EXPECT_EQ(run("Dim n As Integer = 5 : n /= 2 : Print n : n *= 1.5 : Print n"), " 2\n 3\n");
    EXPECT_EQ(runCode("Dim d As Double = 1e30\nDim n As Integer = d"), ErrorCode::NumberOutOfRange);
}

TEST(ScriptRunTests, Expressions) {
    EXPECT_EQ(run("Dim n As Integer\nIf n <> 0 AndAlso 10 \\ n > 1 Then Print 1\nPrint 2"), " 2\n");
    EXPECT_EQ(run("Print 1 OrElse 0 AndAlso 0"), " 0\n");
    EXPECT_EQ(run("Print 7 / 2; 7 \\ 2; -7 \\ 2; -7 Mod 3"), " 3.5 3-3-1\n");
    EXPECT_EQ(run("Dim n As Integer = 1 : Print n AndAlso 5; n = 1 OrElse n = 2; IIf(n, 10, 20)"), "-1-1 10\n");
    EXPECT_EQ(run("Dim t As Boolean = True, f As Boolean : Print t AndAlso f; f OrElse t"), "falsetrue\n");
    EXPECT_EQ(run("Print 1 Shl 4; -16 Shr 2; 6 And 3; 6 Or 3; 6 Xor 3; Not 0; 5 Eqv 3; 5 Imp 3"), " 16-4 2 7 5-1-7-5\n");
    EXPECT_EQ(run("Print \"a\" < \"b\"; \"b\" + \"c\"; \"a\" = \"A\""), "-1bc 0\n");
}

TEST(ScriptRunTests, ArithmeticAtTheLimits) {
    EXPECT_EQ(run("Dim n As Integer = 9223372036854775807 : n += 1 : Print n"), "-9223372036854775808\n");
    EXPECT_EQ(run("Dim n As Integer = 9223372036854775807 : Print n * n; -n - 2"), " 1 9223372036854775807\n");
    const auto outcome = runScript("Dim n As Integer = -9223372036854775807 - 1, m As Integer = -1\nPrint n \\ m; n Mod m; Abs(n)");
    EXPECT_FALSE(outcome.result.error && outcome.result.error->code == ErrorCode::HostError) << outcome.output;
    EXPECT_EQ(runCode("Dim n As Integer\nPrint 1 \\ n"), ErrorCode::DivisionByZero);
    EXPECT_EQ(runCode("Dim n As Integer\nPrint 1 Mod n"), ErrorCode::DivisionByZero);
    EXPECT_EQ(run("Dim d As Double\nPrint 1 / d; -1 / d"), " inf-inf\n");
}

TEST(ScriptRunTests, NumbersDoNotDependOnTheLocale) {
    const std::string before = std::setlocale(LC_ALL, nullptr);
    const auto* changed = std::setlocale(LC_ALL, "de-DE");
    if (changed == nullptr) {
        changed = std::setlocale(LC_ALL, "de_DE.UTF-8");
    }
    const auto text = run("Print 1.5; Str(2.25); Val(\"3.5\")");
    std::setlocale(LC_ALL, before.c_str());
    if (changed == nullptr) {
        GTEST_SKIP() << "No locale with a decimal comma";
    }
    EXPECT_EQ(text, " 1.52.25 3.5\n");
}

TEST(ScriptRunTests, Print) {
    EXPECT_EQ(run("Print \"a\", 5; -5;\nPrint \"b\""), "a             \x20"
                                                       "5-5b\n");
    EXPECT_EQ(run("Print : Print , 1"), "\n               1\n");
    EXPECT_EQ(run("Print \"12345678901234\", 1"), "12345678901234               1\n");
    EXPECT_EQ(run("? 1.5; -1.5; 1e20; 0.1"), " 1.5-1.5 1e+20 0.1\n");
}

// ---------------------------------------------------------------------------
// Control flow
// ---------------------------------------------------------------------------

TEST(ScriptRunTests, Conditions) {
    EXPECT_EQ(run("If 1 Then Print 1 : Print 2 Else Print 3 : Print 4"), " 1\n 2\n");
    EXPECT_EQ(run("If 0 Then Print 1 : Print 2 Else Print 3 : Print 4"), " 3\n 4\n");
    EXPECT_EQ(run("For i As Integer = 1 To 4\nIf i = 1 Then\nPrint \"a\";\nElseIf i = 2 Then\nPrint \"b\";\nElseIf i = 3 Then\nPrint \"c\";\nElse\nPrint \"d\";\nEnd If\nNext"), "abcd");
    EXPECT_EQ(run("Select Case 5\nCase 1 To 5\nPrint 1\nCase 5\nPrint 2\nEnd Select"), " 1\n");
    EXPECT_EQ(run("For i As Integer = 1 To 7\nSelect Case i\nCase 1, 3\nPrint \"a\";\nCase 4 To 5\nPrint \"b\";\nCase Is > 6\nPrint \"c\";\nCase Else\nPrint \"-\";\nEnd Select\nNext"), "a-abb-c");
    EXPECT_EQ(run("Select Case \"b\"\nCase \"a\"\nPrint 1\nCase \"b\"\nPrint 2\nEnd Select"), " 2\n");
    EXPECT_EQ(run("Dim n As Integer\nSelect Case Asc(\"a\") : Case 97 : If 1 Then Exit Select\nPrint 1 : End Select\nPrint 2"), " 2\n");
}

TEST(ScriptRunTests, Loops) {
    EXPECT_EQ(run("Dim limit As Integer = 3\nFor i As Integer = 1 To limit\nlimit = 10\nPrint i;\nNext"), " 1 2 3");
    EXPECT_EQ(run("For i As Integer = 5 To 1 : Print i : Next : Print \"end\""), "end\n");
    EXPECT_EQ(run("Dim i As Integer : For i = 5 To 1 Step -2 : Print i; : Next : Print i"), " 5 3 1-1\n");
    EXPECT_EQ(run("For d As Double = 0 To 1 Step 0.25 : Print d; : Next"), " 0 0.25 0.5 0.75 1");
    EXPECT_EQ(run("For i As Integer = 1 To 3\nWhile 1\nIf i = 2 Then Exit For\nExit While\nWend\nPrint i;\nNext\nPrint \"end\""), " 1end\n");
    EXPECT_EQ(run("For i As Integer = 1 To 5 : If i Mod 2 Then Continue For\nPrint i; : Next"), " 2 4");
    EXPECT_EQ(run("Dim n As Integer\nWhile n < 5\nn += 1\nIf n = 2 Then Continue While\nIf n = 4 Then Exit While\nPrint n;\nWend"), " 1 3");
    EXPECT_EQ(run("Dim n As Integer\nDo Until n = 3 : n += 1 : Print n; : Loop"), " 1 2 3");
    EXPECT_EQ(run("Dim n As Integer\nDo : n += 1 : If n = 2 Then Continue Do\nPrint n; : Loop While n < 4"), " 1 3 4");
    EXPECT_EQ(run("Dim n As Integer\nDo : n += 1 : Print n; : Loop Until n = 2"), " 1 2");
    EXPECT_EQ(run("Dim n As Integer\nDo : n += 1 : If n > 3 Then Exit Do\nLoop\nPrint n"), " 4\n");
}

TEST(ScriptRunTests, ForUpToTheLargestInteger) {
    EXPECT_EQ(run("For i As Integer = 9223372036854775806 To 9223372036854775807 : Print \"x\"; : Next"), "xx");
    EXPECT_EQ(run("For i As Integer = -9223372036854775807 To -9223372036854775807 - 1 Step -1 : Print \"x\"; : Next"), "xx");
}

TEST(ScriptRunTests, LoopVariablesStartFresh) {
    EXPECT_EQ(run("For i As Integer = 1 To 2\nDim n As Integer\nDim a(2) As Integer\nn += i\na(1) += i\nPrint n; a(1);\nNext"), " 1 1 2 2");
}

TEST(ScriptRunTests, Ending) {
    const auto outcome = runScript("Print 1\nQuit\nPrint 2\nSub Quit\nEnd 7\nEnd Sub");
    EXPECT_EQ(outcome.output, " 1\n");
    EXPECT_EQ(outcome.result.exitCode, 7);
    EXPECT_FALSE(outcome.result.error);
    EXPECT_EQ(runScript("Print 1").result.exitCode, 0);
    EXPECT_EQ(runScript("End").result.exitCode, 0);
    EXPECT_EQ(runCode("End 256"), ErrorCode::NumberOutOfRange);
    EXPECT_EQ(runCode("End -1"), ErrorCode::NumberOutOfRange);
}

// ---------------------------------------------------------------------------
// Arrays
// ---------------------------------------------------------------------------

TEST(ScriptRunTests, Arrays) {
    EXPECT_EQ(run("Dim a(3) As Integer : Dim b() As String : Print LBound(a); UBound(a); LBound(b); UBound(b)"), " 0 3 0-1\n");
    EXPECT_EQ(run("Dim a(1) As Integer = {5, 6} : ReDim Preserve a(3) : Print a(1); UBound(a) : Erase a : Print UBound(a)"), " 6 3\n-1\n");
    EXPECT_EQ(run("Dim names(...) As String = {\"a\", \"b\"} : Print UBound(names)"), " 1\n");
    EXPECT_EQ(run("Dim a(-2 To 2) As Integer : a(-2) = 5 : Print a(-2); LBound(a); a(2)"), " 5-2 0\n");
    EXPECT_EQ(run("Dim a(2) As Integer = {1, 2, 3} : ReDim a(1) : Print a(0); a(1) : ReDim a(-1) : Print UBound(a)"), " 0 0\n-1\n");
    EXPECT_EQ(run("Dim a(2) As Integer = {1} : Print a(0); a(1); a(2)"), " 1 0 0\n");
    EXPECT_EQ(run("Dim n As Integer = 4 : Dim a(n) As Integer : Print UBound(a)"), " 4\n");
}

TEST(ScriptRunTests, Swap) {
    EXPECT_EQ(run("Dim a(1) As String = {\"x\", \"y\"} : Swap a(0), a(1) : Print a(0); a(1)"), "yx\n");
    EXPECT_EQ(run("Dim a As Integer = 1, b As Integer = 2 : Swap a, b : Print a; b : Swap a, a : Print a"), " 2 1\n 2\n");
    constexpr std::string_view kPair = "Type Pair\nleft As String\nright As String\nlist(Any) As Integer\nEnd Type\nDim p As Pair, q As Pair\np.left = \"l\" : p.right = \"r\" : ArrayAdd(p.list(), 5)\n";
    EXPECT_EQ(run(std::string { kPair } + "Swap p.left, p.right : Swap p, q\nPrint q.left; q.right; q.list(0); Len(p.left); ArrayLen(p.list())"), "rl 5 0 0\n");
    EXPECT_EQ(run("Dim d(String) As Integer : d(\"a\") = 1 : d(\"b\") = 2 : Swap d(\"a\"), d(\"b\") : Print d(\"a\"); d(\"b\")\nSwap d(\"a\"), d(\"c\")"), " 2 1\nerror 2: The dictionary has no 'c'\n");
    EXPECT_EQ(run("Sub Exchange(ByRef a As String, ByRef b As String)\nSwap a, b\nEnd Sub\nDim s As String = \"1\", t As String = \"2\" : Exchange s, t : Print s; t"), "21\n");
    EXPECT_EQ(check("Dim a As Integer : Swap a, 5"), "1,28: This expression isn't a variable and can't be changed\n");
    EXPECT_EQ(check("Dim a As Integer, b As Double : Swap a, b"), "1,33: 'Swap' needs two variables of the same type, not Integer and Double\n");
    EXPECT_EQ(check("Const c = 1 : Dim a As Integer : Swap a, c"), "1,42: 'c' isn't a variable and can't be changed\n");
}

TEST(ScriptRunTests, ReplacingAPartOfAText) {
    EXPECT_EQ(run("Dim s As String = \"abcdef\" : Mid(s, 2, 3) = \"12\" : Mid(s, 6) = \"XYZ\" : Print s"), "a12deX\n");
    EXPECT_EQ(run("Dim s As String = \"abc\" : Mid(s, 0) = \"x\" : Mid(s, 4) = \"x\" : Mid(s, 1, 0) = \"x\" : Mid(s, 2, 1) = \"xyz\" : Print s"), "axc\n");
    EXPECT_EQ(run("Dim a(1) As String, t As String = \"same\" : a(1) = t : Mid(a(1), 1, 1) = \"g\" : Print a(1); t"), "gamesame\n");
    EXPECT_EQ(check("Mid(\"abc\", 1) = \"x\""), "1,5: Argument 'text' of 'Mid =' has to be a variable\n");
    EXPECT_EQ(run("Dim Mid2 As String = \"abc\" : Print Mid(Mid2, 2)"), "bc\n");
}

TEST(ScriptRunTests, WrongIndex) {
    EXPECT_EQ(run("Dim a(3) As Integer\nPrint a(4)"), "error 2: Index 4 is outside of the bounds 0 To 3\n");
    EXPECT_EQ(run("Dim a(1 To 3) As Integer\na(0) = 1"), "error 2: Index 0 is outside of the bounds 1 To 3\n");
    EXPECT_EQ(run("Dim a() As Integer\nPrint a(0)"), "error 2: Index 0 in an empty array\n");
    EXPECT_EQ(runCode("Dim a() As Integer\nReDim a(5 To 1)"), ErrorCode::InvalidBounds);
    EXPECT_EQ(runCode("Dim a() As Integer\nReDim a(99999999999)"), ErrorCode::InvalidBounds);
    EXPECT_EQ(runCode("Dim a(0) As Integer = {1, 2}"), ErrorCode::InvalidBounds);
}

// ---------------------------------------------------------------------------
// Records
// ---------------------------------------------------------------------------

TEST(ScriptRunTests, Records) {
    constexpr std::string_view types = "Type Asset\nsource As String\nsize As Integer\ntags(Any) As String\nEnd Type\n"
                                       "Type Pack\nfiles(Any) As Asset\nicon As Asset\ncodes(1 To 2) As Integer\nEnd Type\n";
    const auto runWith = [&](const std::string_view source) { return run(std::string { types } + std::string { source }); };
    EXPECT_EQ(runWith("Dim a As Asset, b As Asset\nReDim a.tags(1)\na.tags(0) = \"x\"\nb = a\nb.tags(0) = \"y\"\nb.source = \"s\"\nPrint a.tags(0); b.tags(0); a.source; UBound(b.tags)"), "xy 1\n");
    EXPECT_EQ(runWith("Dim packs(2) As Pack\nReDim (packs(1).files)(3)\npacks(1).files(3).source = \"a.png\"\nPrint packs(1).files(3).source; UBound(packs(0).files); UBound(packs(2).files)"), "a.png-1-1\n");
    EXPECT_EQ(runWith("Dim p As Pack\nPrint LBound(p.codes); UBound(p.codes); p.icon.size\np.icon.size += 5\np.codes(2) -= 3\nPrint p.icon.size; p.codes(2)"), " 1 2 0\n 5-3\n");
    EXPECT_EQ(runWith("Dim p(1) As Pack\nReDim (p(0).files)(2)\nErase p(0).files\nReDim Preserve (p(0).files)(0)\nPrint UBound(p(0).files)"), " 0\n");
    EXPECT_EQ(runWith("Dim list(1) As Asset\nlist(0).size = 1 : list(1).size = 2\nDim a As Asset = list(1)\na.size *= 10\nPrint a.size; list(0).size; list(1).size"), " 20 1 2\n");
    EXPECT_EQ(runWith("Function Make(name As String) As Asset\nDim a As Asset\na.source = name\nReturn a\nEnd Function\nPrint Make(\"x\").source; Len(Make(\"abc\").source)"), "x 3\n");
    EXPECT_EQ(runWith("Dim p As Pack\nPrint p.codes(3)"), "error 12: Index 3 is outside of the bounds 1 To 2\n");
    EXPECT_EQ(runWith("Var a = Make()\na.size += 1\nPrint a.size; Make().size\nFunction Make() As Asset\nDim a As Asset\na.size = 7\nReturn a\nEnd Function"), " 8 7\n");
}

/// They have no name, but each can be used like a part of a variable.
TEST(ScriptRunTests, PartsOfResults) {
    constexpr std::string_view head = "Type T\nx As Integer\nlist(1 To 3) As Integer\nEnd Type\n"
                                      "Function Make(n As Integer) As T\nDim r As T : r.x = n : r.list(2) = n * 2 : Return r\nEnd Function\n"
                                      "Sub Add(ByRef n As Integer)\nn += 1 : Print n;\nEnd Sub\n";
    const auto runWith = [&](const std::string_view source) { return run(std::string { head } + std::string { source }); };
    EXPECT_EQ(runWith("Print Make(3).x; Make(3).list(2); LBound(Make(1).list); UBound(Make(1).list)"), " 3 6 1 3\n");
    EXPECT_EQ(runWith("Add Make(4).x : Add Make(5).list(2) : Print"), " 5 11\n");
    EXPECT_EQ(runWith("For i As Integer = 1 To 3 : Print Make(i).list(2); : Next : Print"), " 2 4 6\n");
    EXPECT_EQ(runWith("Print Make(1).list(4)"), "error 11: Index 4 is outside of the bounds 1 To 3\n");
    EXPECT_EQ(runWith("Add Make(1).list(4)"), "error 11: Index 4 is outside of the bounds 1 To 3\n");
}

// ---------------------------------------------------------------------------
// Procedures
// ---------------------------------------------------------------------------

TEST(ScriptRunTests, Procedures) {
    EXPECT_EQ(run("Greet \"Ann\"\nSub Greet(who As String)\nPrint \"Hi \" & who\nEnd Sub"), "Hi Ann\n");
    EXPECT_EQ(run("Function Factorial(n As Integer) As Integer\nIf n < 2 Then Return 1\nReturn n * Factorial(n - 1)\nEnd Function\nPrint Factorial(20)"), " 2432902008176640000\n");
    EXPECT_EQ(run("Function A() As Integer\nFunction = 3\nPrint \"after\";\nEnd Function\nPrint A()"), "after 3\n");
    EXPECT_EQ(run("Function A(n As Integer) As String\nIf n Then Exit Function\nReturn \"x\"\nEnd Function\nPrint \"[\"; A(1); A(0); \"]\""), "[x]\n");
    EXPECT_EQ(run("Function A() As Integer\nEnd Function\nFunction B() As Boolean\nEnd Function\nFunction C() As String\nEnd Function\nPrint A(); B(); \"[\"; C(); \"]\""), " 0false[]\n");
    EXPECT_EQ(run("Sub A(n As Integer = 5, s As String = \"x\")\nPrint n; s\nEnd Sub\nA\nA 1\nA(2, \"y\")"), " 5x\n 1x\n 2y\n");
    EXPECT_EQ(run("Dim Shared n As Integer\nSub A\nn += 1\nDim n As Integer = 10\nn += 1\nPrint n;\nEnd Sub\nA : A : Print n"), " 11 11 2\n");
    EXPECT_EQ(run("Dim parts() As String : Print Split(\"a,b,c\", \",\", parts()); UBound(parts)"), " 3 2\n");
    EXPECT_EQ(run("Sub Twice(list() As Integer)\nFor i As Integer = LBound(list) To UBound(list) : list(i) *= 2 : Next\nEnd Sub\nDim a(...) As Integer = {1, 2}\nTwice a() : Twice(a()) : Print a(0); a(1)"), " 4 8\n");
}

TEST(ScriptRunTests, References) {
    EXPECT_EQ(run("Sub A(s As String, n As Integer)\ns &= \"!\"\nn = 9\nEnd Sub\nDim t As String = \"a\", m As Integer = 1\nA t, m\nPrint t; m"), "a! 1\n");
    EXPECT_EQ(run("Sub A(ByRef n As Integer, ByVal s As String)\nn += 1\ns = \"\"\nEnd Sub\nDim m As Integer = 1, t As String = \"x\"\nA m, t\nA (m), t\nA m + 1, t\nPrint m; t"), " 3x\n");
    EXPECT_EQ(run("Sub Fill(a() As String)\nReDim a(1)\na(1) = \"x\"\nEnd Sub\nDim b() As String\nFill b()\nPrint UBound(b); b(1)"), " 1x\n");
    EXPECT_EQ(run("Type T\nx As Integer\nlist(Any) As Integer\nEnd Type\nSub A(r As T)\nr.x = 5\nReDim r.list(2)\nB r.list(1), r.list()\nEnd Sub\nSub B(ByRef n As Integer, l() As Integer)\nn = 7\nl(2) = 8\nEnd Sub\nDim v(1) As T\nA v(1)\nPrint v(1).x; v(1).list(1); v(1).list(2); v(0).x"), " 5 7 8 0\n");
    EXPECT_EQ(run("Type T\nx As Integer\nEnd Type\nSub A(ByVal r As T)\nr.x = 5\nEnd Sub\nDim v As T\nA v\nPrint v.x"), " 0\n");
}

TEST(ScriptRunTests, ReferenceToAnElementThatIsRemoved) {
    constexpr std::string_view source = "Type T\ns As String\nEnd Type\n"
                                        "Dim Shared a(3) As String, r(3) As T\n"
                                        "Sub Cut(s As String)\nErase a : Erase r\nPrint \"cut\"\ns = \"x\"\nEnd Sub\n";
    EXPECT_EQ(run(std::string { source } + "Cut a(2)"), "cut\nerror 8: Index 2 in an empty array\n");
    EXPECT_EQ(run(std::string { source } + "Cut r(2).s"), "cut\nerror 8: Index 2 in an empty array\n");
    EXPECT_EQ(run("Dim Shared a(3) As String\nSub Grow(s As String)\nReDim Preserve a(1000)\ns = \"x\"\nEnd Sub\nGrow a(2)\nPrint a(2)"), "x\n");
    // The value of an assignment is calculated before the target is used.
    EXPECT_EQ(run("Dim Shared a(3) As Integer\nFunction F() As Integer\nErase a\nReturn 1\nEnd Function\na(2) = F()"), "error 6: Index 2 in an empty array\n");
    EXPECT_EQ(run("Dim Shared a(3) As Integer\nFunction F() As Integer\nErase a\nReturn 1\nEnd Function\na(2) += F()"), "error 6: Index 2 in an empty array\n");
}

TEST(ScriptRunTests, OrderOfEvaluation) {
    constexpr std::string_view source = "Dim Shared a(3) As Integer\nFunction F() As Integer\nPrint \"f\";\nReturn 1\nEnd Function\nFunction G() As Integer\nPrint \"g\";\nReturn 5\nEnd Function\n";
    EXPECT_EQ(run(std::string { source } + "a(F()) = G()\nPrint a(1)\na(F()) += G()\nPrint a(1)\nPrint F() + G()"), "gf 5\nfg 10\nfg 6\n");
}

// ---------------------------------------------------------------------------
// Errors, cancelling and limits
// ---------------------------------------------------------------------------

TEST(ScriptRunTests, ErrorsNameActiveProcedures) {
    const auto outcome = runScript("Print \"a\"\n\n\nSub Pack(n As Integer)\nPrint 1 \\ n\nEnd Sub\n\n\nPack 1\nPack 0");
    EXPECT_EQ(outcome.output, "a\n 1\nerror 5: Integer division by zero\n");
    ASSERT_TRUE(outcome.result.error);
    const auto& calls = outcome.result.error->calls;
    ASSERT_EQ(calls.size(), 2U);
    EXPECT_EQ(calls[0].procedure, "Pack");
    EXPECT_EQ(calls[0].position.line, 5U);
    EXPECT_EQ(calls[1].procedure, "");
    EXPECT_EQ(calls[1].position.line, 10U);
    EXPECT_NE(outcome.result.exitCode, 0);
}

TEST(ScriptRunTests, NothingRunsWithErrors) {
    EXPECT_EQ(run("Print 1\nPrint \"a\" + 1"), "2,7: The operator '+' can't be used with String and Integer, use '&' to join them as text\n");
}

TEST(ScriptRunTests, Cancelling) {
    using Clock = std::chrono::steady_clock;
    for (const auto* source : { "Do : Loop", "While 1 : Wend", "For i As Integer = 1 To 2 Step 0 : Next", "Sub A : Do : Loop : End Sub\nA" }) {
        std::atomic<bool> cancelled = false;
        std::atomic<Clock::time_point> when;
        std::thread stopper { [&] {
            std::this_thread::sleep_for(std::chrono::milliseconds { 30 });
            when = Clock::now();
            cancelled = true;
        } };
        const auto outcome = runScript(source, makeEnvironment(), { .cancelled = &cancelled });
        const auto took = Clock::now() - when.load();
        stopper.join();
        EXPECT_TRUE(outcome.result.isCancelled) << source << outcome.output;
        EXPECT_FALSE(outcome.result.error);
        EXPECT_LT(took, std::chrono::milliseconds { 100 }) << source;
    }
}

TEST(ScriptRunTests, EndlessRecursion) {
    EXPECT_EQ(runCode("Sub A\nA\nEnd Sub\nA"), ErrorCode::TooManyCalls);
    EXPECT_EQ(runCode("Function A(n As Integer) As Integer\nReturn 1 + (2 * (3 + A(n + 1)))\nEnd Function\nPrint A(1)"), ErrorCode::TooManyCalls);
    // Many variables let it end sooner, before they need much memory.
    std::string variables;
    for (int number = 0; number < 2000; number++) {
        variables += "Dim v" + std::to_string(number) + " As Integer\n";
    }
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(run("Dim Shared n As Integer\nSub A\nn += 1\n" + variables + "A\nEnd Sub\nOn Error Goto Failed\nA\nFailed:\nDim number As Integer = Err\nPrint n < 1000; number <> 0"), "-1-1\n");
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds { 5 });
}

TEST(ScriptRunTests, DeepRecursion) {
    EXPECT_EQ(run("Function A(n As Integer) As Integer\nIf n = 0 Then Return 0\nReturn 1 + A(n - 1)\nEnd Function\nPrint A(5000)"), " 5000\n");
    const auto nested = "Function A(n As Integer) As Integer\nIf n = 0 Then Return 0\nReturn " + std::string(90, '(') + "A(n - 1)" + std::string(90, ')') + "\nEnd Function\nPrint A(3)";
    EXPECT_EQ(run(nested), " 0\n");
}

/// Arrays of numbers are stored without a `Value` for each element. Nothing of that shows.
TEST(ScriptRunTests, ElementsOfNumbers) {
    for (const auto* const type : { "Boolean", "Integer", "Double" }) {
        std::string source = "Type T\na(2) As NUMBER\nEnd Type\nSub Turn(ByRef v As NUMBER)\nv = Not CBool(v)\nEnd Sub\nDim r As T, d(String) As T, b(1 To 3) As NUMBER\n"
                             "b(2) = 1 : Turn b(3) : Swap b(1), b(2)\nIf b(1) AndAlso b(3) AndAlso Not CBool(b(2)) Then Print \"swapped\"\n"
                             "r.a(0) = b(1) : d(\"k\") = r : Turn d(\"k\").a(0) : Turn d(\"k\").a(2)\n"
                             "If r.a(0) AndAlso Not CBool(r.a(2)) AndAlso Not CBool(d(\"k\").a(0)) AndAlso d(\"k\").a(2) Then Print \"copied\"\n"
                             "ReDim Preserve b(1 To 70)\nIf b(1) AndAlso b(3) AndAlso Not CBool(b(70)) Then Print UBound(b)\n"
                             "Dim last As NUMBER = b(70)\nTurn b(70)\nIf Not CBool(last) AndAlso b(70) Then Print \"changed\"\nb(71) = 0";
        constexpr std::string_view kName = "NUMBER";
        for (auto place = source.find(kName); place != std::string::npos; place = source.find(kName)) {
            source.replace(place, kName.size(), type);
        }
        EXPECT_EQ(run(source), "swapped\ncopied\n 70\nchanged\nerror 17: Index 71 is outside of the bounds 1 To 70\n") << type;
    }
}

TEST(ScriptRunTests, RunsAreIndependent) {
    const auto script = Script::compile({ .text = "Dim Shared n As Integer\nn += 1\nPrint n", .origin = "test" }, makeEnvironment());
    ASSERT_TRUE(script);
    std::string output;
    const RunOptions options { .print = [&](const std::string_view text) { output += text; } };
    EXPECT_EQ(script->run(options).exitCode, 0);
    EXPECT_EQ(script->run(options).exitCode, 0);
    EXPECT_EQ(output, " 1\n 1\n");
}

TEST(ScriptRunTests, CopiesAreIndependent) {
    EXPECT_EQ(run("Dim a As String = \"x\", b As String = a\na &= a : b &= \"y\" : Print a; b"), "xxxy\n");
    EXPECT_EQ(run("Type T\ns As String\nlist(1) As Integer\nEnd Type\nDim a As T, b As T = a\n"
                  "a.list(0) = 1 : b.list(0) = 2 : b.s = \"b\"\nDim c(1) As T\nc(0) = a : c(1) = a : c(1).list(1) = 5\n"
                  "Print a.list(0); b.list(0); c(0).list(1); c(1).list(1); a.s; b.s"),
        " 1 2 0 5b\n");
    // By value, by reference, and as a result.
    EXPECT_EQ(run("Dim Shared text As String = \"a\"\nFunction F(ByVal s As String, ByRef r As String) As String\ns &= \"s\" : r &= \"r\" : text &= \"t\"\nReturn s\nEnd Function\n"
                  "Dim result As String = F(text, text)\nPrint text; \" \"; result"),
        "art as\n");
    // Functions of the host that change a variable.
    EXPECT_EQ(run("Dim a() As String, n As Integer = Split(\"1,2\", \",\", a())\nDim s As String = Join(a(), \"+\")\nn = Split(\"3\", \",\", a())\nPrint s; a(0); n"), "1+23 1\n");
    // Emptying one leaves the other.
    EXPECT_EQ(run("Type T\nlist(Any) As Integer\nEnd Type\nDim a As T\nReDim a.list(1 To 3)\na.list(3) = 7\nDim b As T = a, c As T = a\nErase a.list\nReDim b.list(1)\n"
                  "Print UBound(a.list); LBound(a.list); UBound(b.list); b.list(1); c.list(3)"),
        "-1 0 1 0 7\n");
}

/// Both use the texts of the bytecode.
TEST(ScriptRunTests, RunsAtTheSameTime) {
    const auto script = Script::compile({ .text = "Dim s As String\nFor i As Integer = 1 To 3000\nDim t As String = \"constant\"\nt &= \"!\"\ns = t & \"constant\"\nNext\nPrint s", .origin = "test" }, makeEnvironment());
    ASSERT_TRUE(script.has_value());
    std::array<std::string, 4> outputs;
    {
        std::vector<std::future<RunResult>> runs;
        for (auto& output : outputs) {
            runs.push_back(std::async(std::launch::async, [&script, &output] { return script->run({ .print = [&output](const std::string_view text) { output += text; } }); }));
        }
    }
    for (const auto& output : outputs) {
        EXPECT_EQ(output, "constant!constant\n");
    }
}

TEST(ScriptRunTests, LongTexts) {
    EXPECT_EQ(run("Dim s As String\nFor i As Integer = 1 To 20000\ns &= \"x\"\nNext\nPrint Len(s)"), " 20000\n");
}

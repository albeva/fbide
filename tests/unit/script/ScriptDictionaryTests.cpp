//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ScriptTestSupport.hpp"

using namespace fbide::script;
using namespace fbide::script::test;

TEST(ScriptDictionaryTests, Entries) {
    EXPECT_EQ(run("Dim ages(String) As Integer : ages(\"Ann\") = 30 : ages(\"Bob\") = 41 : ages(\"Ann\") += 1 : Print ages(\"Ann\"); ages(\"Bob\"); ArrayLen(ages())"), " 31 41 2\n");
    // Each byte counts, also in a long key.
    EXPECT_EQ(run("Dim d(String) As String\nd(\"a\") = \"small\" : d(\"A\") = \"large\" : d(\"\") = \"none\" : d(String(1000, \"x\")) = \"long\"\nPrint d(\"a\"); d(\"A\"); d(\"\"); d(String(1000, \"x\")); ArrayLen(d())"), "smalllargenonelong 4\n");
    EXPECT_EQ(run("Dim Shared d(String) As Boolean\nSub Mark(key As String)\nd(key) = True\nEnd Sub\nMark \"x\"\nPrint d(\"x\")"), "true\n");
}

TEST(ScriptDictionaryTests, MissingEntries) {
    EXPECT_EQ(run("Dim count(String) As Integer : count(\"a\") += 1 : count(\"b\") += 1 : count(\"a\") += 1 : Print count(\"a\"); count(\"b\")"), " 2 1\n");
    EXPECT_EQ(run("Dim ages(String) As Integer\nPrint ages(\"Eve\")"), "error 2: The dictionary has no 'Eve'\n");
    EXPECT_EQ(run("Type Item\nname As String\nsize As Integer\nEnd Type\nDim items(String) As Item\nitems(\"x\").size = 5\nPrint Len(items(\"x\").name); items(\"x\").size\nPrint items(\"y\").size"), " 0 5\nerror 8: The dictionary has no 'y'\n");
    // An argument by reference has to be there, like an element of an array.
    EXPECT_EQ(run("Sub Fill(ByRef text As String)\ntext &= \"x\"\nEnd Sub\nDim d(String) As String\nd(\"b\") = \"b\" : Fill d(\"b\") : Print d(\"b\") : Fill d(\"a\")"), "bx\nerror 5: The dictionary has no 'a'\n");
    // The value is evaluated first, so its error leaves no entry.
    EXPECT_EQ(run("On Error Goto Failed\nDim d(String) As Integer\nd(\"a\") = d(\"b\")\nFailed: Print Err; KeyExists(d(), \"a\"); KeyExists(d(), \"b\")"), " 6falsefalse\n");
}

TEST(ScriptDictionaryTests, KeysOfOtherTypes) {
    EXPECT_EQ(run("Dim d(Integer) As String : d(3) = \"c\" : d(-1) = \"a\" : d(1 + 1) = \"b\"\nDim k() As Integer : Print ArrayKeys(d, k); : For i As Integer = 0 To UBound(k) : Print k(i); d(k(i)); : Next\nErase d(3) : Print KeyExists(d, 3); KeyExists(d, 2) : Print d(3)"), " 3-1a 2b 3cfalsetrue\nerror 3: The dictionary has no 3\n");
    EXPECT_EQ(run("Dim d(Double) As String : d(0.5) = \"half\" : d(1) = \"one\" : d(-0.0) = \"zero\"\nPrint d(0.5); d(1.0); d(0); ArrayLen(d) : Print d(0.25)"), "halfonezero 3\nerror 2: The dictionary has no 0.25\n");
    EXPECT_EQ(run("Dim d(Boolean) As Integer : d(True) = 1 : d(5 > 4) += 1 : Print d(True); KeyExists(d, False)\nDim k() As Boolean : Print ArrayKeys(d, k); k(0)"), " 2false\n 1true\n");
    // What isn't a number is one key, and the last.
    EXPECT_EQ(run("Dim d(Double) As Integer, none As Double = Sqr(-1)\nd(none) += 1 : d(5) = 5 : d(none) += 1 : d(-5) = -5 : Print d(none); ArrayLen(d);\nDim k() As Double : ArrayKeys(d, k) : Print k(0); k(1); KeyExists(d, none) : Erase d(none) : Print ArrayLen(d)"), " 2 3-5 5true\n 2\n");
}

TEST(ScriptDictionaryTests, KeysOfAnEnum) {
    constexpr std::string_view kColor = "Enum Color\nRed, Green\nEnd Enum\n";
    EXPECT_EQ(run(std::string { kColor } + "Dim names(Color) As String : names(Red) = \"r\" : names(Color.Green) = \"g\" : Print names(Color.Red); names(1); KeyExists(names, 5)"), "rgfalse\n");
    EXPECT_EQ(run(std::string { kColor } + "Type Paint\namount(Color) As Double\nEnd Type\nSub Mix(p(Color) As Double, q As Double(Color))\np(Red) = 0.5 : q(Green) = 1.5\nEnd Sub\nDim p As Paint\nMix p.amount, p.amount : Print p.amount(Red); p.amount(Green)"), " 0.5 1.5\n");
    EXPECT_EQ(run("Namespace N\nEnum Kind\nOne = 1\nEnd Enum\nDim Shared a(Kind) As Integer\nEnd Namespace\nDim b(N.Kind) As Integer : b(N.One) = 2 : N.a(N.Kind.One) = 3 : Print ArrayLen(b); N.a(1)"), " 1 3\n");
    // The name of a constant is a bound, also when a type has the same name.
    EXPECT_EQ(run("Const Size = 3\nDim a(Size) As Integer : Print UBound(a)"), " 3\n");
    EXPECT_EQ(check("Type P\nx As Integer\nEnd Type\nDim d(P) As Integer"), "4,7: The index of a dictionary has to be Boolean, Integer, Double, String or an Enum, not P\n");
    EXPECT_EQ(check("Dim d As Integer(Colour)"), "1,18: Unknown type 'Colour'\n");
}

/// What changes an entry creates it, and what only looks at it doesn't.
TEST(ScriptDictionaryTests, ChangedByAFunction) {
    EXPECT_EQ(run("Dim d(String) As String() : ArrayAdd d(\"a\"), \"x\" : ArrayAdd d(\"a\"), \"y\" : Print Join(d(\"a\"), \",\"); ArrayLen(d) : Print ArrayLen(d(\"b\"))"), "x,y 1\nerror 1: The dictionary has no 'b'\n");
}

TEST(ScriptDictionaryTests, Removing) {
    EXPECT_EQ(run("Dim ages(String) As Integer\nages(\"Ann\") = 1\nErase ages(\"Ann\") : Print KeyExists(ages(), \"Ann\")\nErase ages(\"Ann\") : Print KeyExists(ages(), \"Ann\")"), "false\nfalse\n");
    EXPECT_EQ(run("Dim d(String) As Integer\nd(\"a\") = 1 : d(\"b\") = 2\nErase d : Print ArrayLen(d()) : d(\"a\") += 1 : Print d(\"a\")"), " 0\n 1\n");
}

TEST(ScriptDictionaryTests, InRecords) {
    constexpr std::string_view kConfig = "Type Config\noptions(String) As String\nEnd Type\nDim a As Config\na.options(\"x\") = \"one\"\n";
    EXPECT_EQ(run(std::string { kConfig } + "Dim b As Config = a\nb.options(\"x\") = \"two\" : b.options(\"y\") = \"new\"\nPrint a.options(\"x\"); ArrayLen(a.options()); b.options(\"x\"); ArrayLen(b.options())"), "one 1two 2\n");
    EXPECT_EQ(run(std::string { kConfig } + "Dim all(String) As Config\nall(\"debug\") = a : all(\"debug\").options(\"x\") &= \"!\" : all(\"release\").options(\"z\") = \"zed\"\nPrint all(\"debug\").options(\"x\"); all(\"release\").options(\"z\"); a.options(\"x\")"), "one!zedone\n");
    EXPECT_EQ(run(std::string { kConfig } + "Dim list(1) As Config\nlist(1) = a\nlist(1).options(\"x\") = \"w\"\nErase list(1).options(\"none\")\nPrint list(1).options(\"x\"); ArrayLen(list(0).options())"), "w 0\n");
}

TEST(ScriptDictionaryTests, Parameters) {
    EXPECT_EQ(run("Sub Count(words() As String, result(String) As Integer)\nFor i As Integer = 0 To UBound(words)\nresult(words(i)) += 1\nNext\nEnd Sub\nDim words() As String, n(String) As Integer\nSplit(\"a b a\", \" \", words())\nCount words(), n()\nPrint n(\"a\"); n(\"b\")"), " 2 1\n");
}

TEST(ScriptDictionaryTests, LocalVariablesStartEmpty) {
    EXPECT_EQ(run("Sub S()\nDim d(String) As Integer\nd(\"a\") += 1\nPrint d(\"a\"); ArrayLen(d());\nEnd Sub\nS : S\nFor i As Integer = 1 To 2\nDim e(String) As Integer\ne(Str(i)) = i : Print ArrayLen(e());\nNext"), " 1 1 1 1 1 1");
}

TEST(ScriptDictionaryTests, EntryThatIsRemovedWhileItIsUsed) {
    // The reference stays valid, but what it refers to is no longer there.
    const auto output = run("Dim Shared d(String) As Integer\nSub S(ByRef n As Integer)\nErase d\nn = 5\nEnd Sub\nd(\"a\") = 1\nS d(\"a\")\nPrint ArrayLen(d())");
    EXPECT_TRUE(output == " 0\n" || output == " 1\n" || output.starts_with("error 4: ")) << output;
}

TEST(ScriptDictionaryTests, WrongUse) {
    const auto check = [](const std::string& line) { return test::check("Dim ages(String) As Integer, list() As Integer\n" + line); };
    EXPECT_EQ(check("ages(1) = 5"), "2,6: The index of 'ages' has to be String, not Integer\n");
    EXPECT_EQ(check("ages(\"a\") = \"x\""), "2,13: The value of 'ages' has to be Integer, not String\n");
    EXPECT_EQ(check("Print ages"), "2,7: 'ages' is a dictionary and needs an index here\n");
    EXPECT_EQ(check("Print UBound(ages)"), "2,7: 'UBound' needs an array, not Integer(String)\n");
    EXPECT_EQ(check("ReDim ages(5)"), "2,7: 'ages' is a dictionary and has no bounds\n");
    EXPECT_EQ(check("ages = 5"), "2,8: The value of 'ages' has to be Integer(String), not Integer\n");
    EXPECT_EQ(check("Erase list(0)"), "2,7: 'list' isn't an array\n");
    EXPECT_EQ(check("Dim d(String) As Integer = {1, 2}"), "2,5: A dictionary can't start with a list. Assign its entries one by one\n");
    EXPECT_EQ(check("Sub S(d(String) As Integer) : End Sub\nS list()"), "3,3: Argument 'd' of 'S' has to be Integer(String), not Integer()\n");
    EXPECT_EQ(check("Sub S(d(String) As String) : End Sub\nS ages()"), "3,3: Argument 'd' of 'S' has to be String(String), not Integer(String)\n");
}

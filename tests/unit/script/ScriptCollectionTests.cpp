//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <chrono>
#include "ScriptTestSupport.hpp"

using namespace fbide::script;
using namespace fbide::script::test;

namespace {

/// Runs code with the array `a` of numbers, and shows the array at the end.
auto withNumbers(const std::string& values, const std::string& code) -> std::string {
    return run("Dim a(...) As Integer = {" + values + "}\n" + code + "\nPrint \"|\"; LBound(a);\nFor i As Integer = LBound(a) To UBound(a)\nPrint a(i);\nNext");
}

} // namespace

TEST(ScriptCollectionTests, AddingAndRemoving) {
    EXPECT_EQ(withNumbers("1, 2", "ArrayAdd(a(), 3) : Print ArrayLen(a());"), " 3| 0 1 2 3");
    EXPECT_EQ(withNumbers("1, 2", "ArrayInsert(a(), 0, 9) : ArrayInsert(a(), 3, 8) : ArrayInsert a(), 1, 7"), "| 0 9 7 1 2 8");
    EXPECT_EQ(withNumbers("1, 2, 3", "ArrayRemove(a(), 1) : ArrayRemove(a(), 1)"), "| 0 1");
    EXPECT_EQ(withNumbers("1, 2, 3", "ArrayReverse(a())"), "| 0 3 2 1");
    EXPECT_EQ(run("Dim a() As String : ArrayAdd(a(), \"x\") : Print LBound(a); UBound(a); a(0) : ArrayRemove(a(), 0) : Print ArrayLen(a())"), " 0 0x\n 0\n");
    EXPECT_EQ(run("Dim a(5 To 6) As Integer\nArrayAdd(a(), 7) : ArrayInsert(a(), 5, 4) : Print LBound(a); UBound(a); a(5); a(8)\nArrayRemove(a(), 5) : Print LBound(a); UBound(a)"), " 5 8 4 7\n 5 7\n");
    EXPECT_EQ(withNumbers("1", "ArrayInsert(a(), 2, 5)"), "error 2: Index 2 is outside of the bounds 0 To 0\n");
    EXPECT_EQ(withNumbers("1", "ArrayRemove(a(), -1)"), "error 2: Index -1 is outside of the bounds 0 To 0\n");
    EXPECT_EQ(run("Dim a() As Integer : ArrayRemove(a(), 0)"), "error 1: Index 0 in an empty array\n");
    EXPECT_EQ(run("On Error Goto Failed\nDim a() As Integer : ArrayRemove(a(), 0)\nFailed: Print Err"), " 6\n");
}

TEST(ScriptCollectionTests, AnyType) {
    constexpr std::string_view kItem = "Type Item\nname As String\ntags(Any) As String\nEnd Type\nDim items() As Item, one As Item\none.name = \"first\" : ArrayAdd(one.tags(), \"t\")\n";
    EXPECT_EQ(run(std::string { kItem } + "ArrayAdd(items(), one) : one.name = \"second\" : ArrayAdd(items(), one)\nArrayAdd(items(0).tags(), \"u\")\nPrint items(0).name; ArrayLen(items(0).tags()); items(1).name; ArrayLen(items(1).tags()); ArrayLen(one.tags())"), "first 2second 1 1\n");
    EXPECT_EQ(run(std::string { kItem } + "Dim copy() As Item\nArrayAdd(items(), one) : ArrayCopy(items(), copy()) : copy(0).name = \"copy\" : Print items(0).name; copy(0).name"), "firstcopy\n");
    // A number gets the type of the array.
    EXPECT_EQ(run("Dim a() As Double : ArrayAdd(a(), 1) : ArrayAdd(a(), 0.5) : Print a(0) / 2; a(1)"), " 0.5 0.5\n");
}

TEST(ScriptCollectionTests, WrongTypes) {
    EXPECT_EQ(check("Dim a() As Integer\nArrayAdd(a(), \"x\")"), "2,15: Argument 'value' of 'ArrayAdd' has to be Integer, not String\n");
    EXPECT_EQ(check("Type Item\nname As String\nEnd Type\nDim items() As Item\nArrayAdd(items(), 5)"), "5,19: Argument 'value' of 'ArrayAdd' has to be Item, not Integer\n");
    EXPECT_EQ(check("Dim a() As Integer\nArrayAdd(a, 5)"), "2,10: Argument 'list' of 'ArrayAdd' is an array, write it with '()' after its name\n");
    EXPECT_EQ(check("Dim a() As Integer, b() As String\nArrayCopy(a(), b())"), "2,1: No form of 'ArrayCopy' fits the arguments (Integer(), String())\n");
    EXPECT_EQ(check("Type Item\nname As String\nEnd Type\nDim items() As Item\nArraySort(items())"), "5,1: No form of 'ArraySort' fits the arguments (Item())\n");
}

TEST(ScriptCollectionTests, Sorting) {
    EXPECT_EQ(run("Dim a(...) As String = {\"pear\", \"apple\", \"fig\"} : ArraySort(a()) : Print a(0); \" \"; a(1); \" \"; a(2)"), "apple fig pear\n");
    EXPECT_EQ(withNumbers("3, -1, 2, -1", "ArraySort(a())"), "| 0-1-1 2 3");
    EXPECT_EQ(run("Dim a(...) As Double = {2.5, -1, 0.5} : ArraySort(a()) : Print a(0); a(1); a(2)"), "-1 0.5 2.5\n");
    EXPECT_EQ(run("Dim a(...) As String = {\"b\", \"B\", !\"\\&hE4\", \"\", \"a\"} : ArraySort(a()) : Print Join(a(), \",\") = !\",B,a,b,\\&hE4\""), "-1\n");
    EXPECT_EQ(run("Dim a(3 To 4) As Integer = {2, 1} : ArraySort(a()) : Print LBound(a); a(3); a(4)"), " 3 1 2\n");
    // What isn't a number comes last, so the order of the others is right.
    EXPECT_EQ(run("Dim a(3) As Double = {3, 0, 1, 2}\na(1) = Sqr(-1)\nArraySort(a()) : Print a(0); a(1); a(2); a(3) = a(3)"), " 1 2 3 0\n");
}

TEST(ScriptCollectionTests, SortingWithAnotherArray) {
    constexpr std::string_view kSource = R"(Type File
    path As String
    size As Integer
End Type
Dim files() As File, sizes() As Integer
Dim paths(...) As String = {"a", "b", "c", "d"}
For i As Integer = 0 To 3
    Dim f As File
    f.path = paths(i) : f.size = (i * 7) Mod 3
    ArrayAdd(files(), f) : ArrayAdd(sizes(), f.size)
Next
ArraySort(sizes(), files())
For i As Integer = 0 To 3
    Print files(i).path; files(i).size; sizes(i);
Next
)";
    EXPECT_EQ(run(kSource), "a 0 0d 0 0b 1 1c 2 2"); // Equal ones keep their order.
    EXPECT_EQ(run("Dim a(2) As Integer, b(1) As String : ArraySort(a(), b())"), "error 1: Both arrays need the same number of elements, not 3 and 2\n");
    EXPECT_EQ(run("Dim a(...) As Integer = {2, 1} : ArraySort(a(), a()) : Print a(0); a(1)"), " 1 2\n");
}

TEST(ScriptCollectionTests, Finding) {
    EXPECT_EQ(withNumbers("5, 6, 5", "Print ArrayFind(a(), 5); ArrayFind(a(), 6); ArrayFind(a(), 7); Contains(a(), 6); Contains(a(), 7);"), " 0 1-1truefalse| 0 5 6 5");
    EXPECT_EQ(run("Dim a(1 To 2) As String = {\"x\", \"y\"} : Print ArrayFind(a(), \"y\"); ArrayFind(a(), \"Y\"); Contains(\"abc\", \"b\")"), " 2 0true\n");
}

TEST(ScriptCollectionTests, Dictionaries) {
    EXPECT_EQ(run("Dim ages(String) As Integer, names() As String\nages(\"Bob\") = 41 : ages(\"Ann\") = 30\nPrint ArrayKeys(ages(), names()); names(0); names(1); UBound(names)"), " 2AnnBob 1\n");
    EXPECT_EQ(run("Dim a(String) As Integer, b(String) As Integer\na(\"x\") = 1 : b(\"old\") = 1 : ArrayCopy(a(), b()) : b(\"x\") = 2 : Print a(\"x\"); b(\"x\"); ArrayLen(b())"), " 1 2 1\n");
    EXPECT_EQ(run("Type Item\nname As String\nEnd Type\nDim d(String) As Item\nd(\"x\").name = \"y\" : Print KeyExists(d(), \"x\"); KeyExists(d(), \"X\"); ArrayLen(d())"), "truefalse 1\n");
}

TEST(ScriptCollectionTests, AddingToLargeArrays) {
    // Copying the array for each element would take minutes.
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(run("Dim a() As Integer\nFor i As Integer = 1 To 100000\nArrayAdd(a(), i)\nNext\nPrint UBound(a); a(99999)"), " 99999 100000\n");
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds { 20 });
}

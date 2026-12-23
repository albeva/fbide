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

using Codes = std::vector<ErrorCode>;
const Codes kNone {};

} // namespace

// ---------------------------------------------------------------------------
// Names
// ---------------------------------------------------------------------------

TEST(ScriptCheckerTests, UndeclaredNames) {
    EXPECT_EQ(check("total = 1"), "1,1: Unknown name 'total'\n");
    EXPECT_EQ(check("Print total"), "1,7: Unknown name 'total'\n");
    EXPECT_EQ(check("Print Totals(1, x)"), "1,7: Unknown name 'Totals'\n1,17: Unknown name 'x'\n");
    EXPECT_EQ(check("Dim a As Asset"), "1,10: Unknown type 'Asset'\n");
    EXPECT_EQ(codes("Dim x As Integer = x"), Codes { ErrorCode::UnknownName });
}

TEST(ScriptCheckerTests, NamesFromLinesWithErrorsAreNotReportedAgain) {
    EXPECT_EQ(codes("Dim n As Long\nn = 1\nPrint n"), Codes { ErrorCode::Unsupported });
    EXPECT_EQ(codes("Type T\nx As Long\nEnd Type\nDim a As T\na.x = 1"), Codes { ErrorCode::Unsupported });
}

TEST(ScriptCheckerTests, Scopes) {
    EXPECT_EQ(codes("If 1 Then\nDim a As Integer\nEnd If\nPrint a"), Codes { ErrorCode::UnknownName });
    EXPECT_EQ(codes("For i As Integer = 1 To 2 : Next\nPrint i"), Codes { ErrorCode::UnknownName });
    EXPECT_EQ(codes("Dim a As Integer\nIf 1 Then\nDim a As String = \"x\"\nPrint a\nEnd If\na = 1"), kNone);
    EXPECT_EQ(check("Dim count As Integer\nDim Count As Integer"), "2,5: The name 'Count' is already used\n");
    EXPECT_EQ(codes("Sub A(x As Integer)\nDim x As Integer\nEnd Sub"), Codes { ErrorCode::DuplicateName });
    EXPECT_EQ(codes("Sub A : End Sub\nSub a : End Sub"), Codes { ErrorCode::DuplicateName });
    EXPECT_EQ(codes("Sub A : End Sub\nDim a As Integer"), Codes { ErrorCode::DuplicateName });
    EXPECT_EQ(codes("Do\nDim a As Integer\nLoop Until a = 1"), Codes { ErrorCode::UnknownName });
    EXPECT_EQ(codes("Select Case 1\nCase 1\nDim a As Integer\nCase 2\nDim a As String\nEnd Select"), kNone);
}

TEST(ScriptCheckerTests, VariablesOfTheMainProgram) {
    EXPECT_EQ(check("Dim total As Integer\nSub A\ntotal = 1\nEnd Sub"), "3,1: 'total' belongs to the main program. Declare it with 'Dim Shared' to use it in a procedure\n");
    EXPECT_EQ(codes("Dim Shared total As Integer\nSub A\ntotal = 1\nEnd Sub"), kNone);
    EXPECT_EQ(codes("Sub A\ntotal = 1\nEnd Sub\nDim Shared total As Integer"), Codes { ErrorCode::UnknownName });
    EXPECT_EQ(codes("Sub A\nDim Shared total As Integer\nEnd Sub"), Codes { ErrorCode::MisplacedStatement });
    EXPECT_EQ(codes("If 1 Then\nDim Shared total As Integer\nEnd If"), Codes { ErrorCode::MisplacedStatement });
}

TEST(ScriptCheckerTests, Constants) {
    EXPECT_EQ(codes("Const kA = 1, kB = kA + 1\nConst kC As Double = kB\nDim x(kB) As Double = {kC}"), kNone);
    EXPECT_EQ(codes("Sub A\nPrint kLate\nEnd Sub\nConst kLate = 5"), kNone);
    EXPECT_EQ(check("Const a = 1\na = 2"), "2,1: 'a' is a constant and can't be changed\n");
    EXPECT_EQ(check("Dim n As Integer\nConst a = n"), "2,11: Unknown name 'n'\n");
    EXPECT_EQ(check("Const a = Len(\"x\")"), "1,11: The value of 'a' has to be a constant\n");
    EXPECT_EQ(codes("Const a As Integer = \"x\""), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Const a = 1 \\ 0"), Codes { ErrorCode::DivisionByZero });
    EXPECT_EQ(codes("Const a = \"x\" & 5 & True : Print a"), kNone);
    EXPECT_EQ(codes("Const a = 1\nConst a = 2"), Codes { ErrorCode::DuplicateName });
    EXPECT_EQ(codes("Sub A\nConst b = 1\nPrint b\nEnd Sub\nPrint b"), Codes { ErrorCode::UnknownName });
}

TEST(ScriptCheckerTests, ScriptNamesWinOverHostNames) {
    EXPECT_EQ(codes("Dim len As Integer = 5\nlen = 6\nPrint len"), kNone);
    EXPECT_EQ(codes("Sub Trim(n As Integer) : End Sub\nTrim 5"), kNone);
    EXPECT_EQ(check("Dim len As Integer\nPrint len(\"x\")"), "2,7: 'len' isn't an array or a function\n");
}

TEST(ScriptCheckerTests, NoLabels) {
    EXPECT_EQ(check("again:\nPrint 1"), "1,1: Unknown name 'again'. Scripts have no labels\n");
}

// ---------------------------------------------------------------------------
// Types of statements and operators
// ---------------------------------------------------------------------------

TEST(ScriptCheckerTests, Assignments) {
    EXPECT_EQ(check("Dim n As Integer\nn = \"x\""), "2,5: The value of 'n' has to be Integer, not String\n");
    EXPECT_EQ(check("Dim s As String = 5"), "1,19: The value of 's' has to be String, not Integer\n");
    EXPECT_EQ(codes("Dim n As Integer = 1.5\nDim d As Double = 1\nDim b As Boolean = 5\nn = d\nd = n\nn = b"), kNone);
    EXPECT_EQ(codes("Dim s As String\ns += \"x\"\ns &= 5\ns &= True"), kNone);
    EXPECT_EQ(check("Dim s As String\ns += 5"), "2,1: The operator '+' can't be used with String and Integer, use '&' to join them as text\n");
    EXPECT_EQ(codes("Dim s As String\ns -= \"x\""), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Dim n As Integer\nn &= 5"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("5 = 6"), Codes { ErrorCode::SyntaxError });
    EXPECT_EQ(codes("Len(\"x\") = 6"), Codes { ErrorCode::NotAssignable });
    EXPECT_EQ(codes("Dim a(2) As Integer\nDim b(2) As Integer\na = b"), Codes { ErrorCode::NotAssignable });
    EXPECT_EQ(codes("Dim a(2) As Integer\na = 5"), Codes { ErrorCode::NotAssignable });
    EXPECT_EQ(codes("Var x = 5\nx = \"a\""), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Dim x() As String\nSplit \"a\", \",\", x()\nx(0) = \"b\"\nReDim x(5)"), kNone);
}

TEST(ScriptCheckerTests, Operators) {
    EXPECT_EQ(check("Print \"a\" + 1"), "1,7: The operator '+' can't be used with String and Integer, use '&' to join them as text\n");
    EXPECT_EQ(codes("Print \"a\" < 1"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Print True + 1"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Print True < False"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Print Not \"a\""), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Print -\"a\""), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Print \"a\" And 1"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Print IIf(1, \"a\", 5)"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Print IIf(\"a\", 1, 5)"), Codes { ErrorCode::TypeMismatch });
    // Each error once, and nothing is calculated with the wrong value.
    EXPECT_EQ(codes("Print 1e300 \\ 2; 5 And 1e300; Not 1e300 : Select Case 1 : Case 1e300 Mod 2 : End Select"), (Codes { ErrorCode::NumberOutOfRange, ErrorCode::NumberOutOfRange, ErrorCode::NumberOutOfRange, ErrorCode::NumberOutOfRange }));
    EXPECT_EQ(codes("Print IIf(1, 5, 1.5); IIf(\"a\" = \"b\", \"x\", \"y\")"), kNone);
    EXPECT_EQ(codes("Dim a(1) As Integer, b(1) As Integer\nPrint a = b"), (Codes { ErrorCode::WrongUse, ErrorCode::WrongUse }));
}

TEST(ScriptCheckerTests, WrongTypesInStatements) {
    EXPECT_EQ(check("If \"x\" Then Print 1"), "1,4: A condition has to be Boolean, not String\n");
    EXPECT_EQ(codes("While \"x\" : Wend"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Do Until \"x\" : Loop"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Do : Loop While \"x\""), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Select Case 5\nCase \"x\"\nEnd Select"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Select Case \"a\"\nCase \"a\" To \"c\", Is > \"x\"\nEnd Select"), kNone);
    EXPECT_EQ(codes("Dim a(1) As Integer\nSelect Case a\nCase 1\nEnd Select"), Codes { ErrorCode::WrongUse });
    EXPECT_EQ(codes("For i As String = \"a\" To \"b\" : Next"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("For i As Integer = 1 To \"b\" : Next"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Dim a(1) As Integer\nPrint a"), Codes { ErrorCode::WrongUse });
    EXPECT_EQ(codes("Dim a(1) As Integer\nPrint a(\"x\")"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Dim a(1) As Integer\nPrint a(1, 2)"), Codes { ErrorCode::Unsupported });
    EXPECT_EQ(codes("End \"x\""), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Print UBound(5)"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("For i = 1 To 3 : Next"), Codes { ErrorCode::UnknownName });
}

TEST(ScriptCheckerTests, Arrays) {
    EXPECT_EQ(check("Dim n As Integer\nReDim n(5)"), "2,7: 'n' isn't an array\n");
    EXPECT_EQ(codes("ReDim n(5) As Integer"), Codes { ErrorCode::UnknownName });
    EXPECT_EQ(codes("Dim a() As Integer\nReDim a(5) As String"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Dim a() As Integer\nReDim a(\"x\")"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Dim a(\"any\") As Integer"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Erase Left(\"a\", 1)"), Codes { ErrorCode::WrongUse });
    EXPECT_EQ(codes("Dim a(1) As Integer = {1, \"x\"}"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Dim a(...) As Integer"), Codes { ErrorCode::SyntaxError });
    EXPECT_EQ(codes("Dim a() As Integer = {1}"), Codes { ErrorCode::SyntaxError });
    EXPECT_EQ(codes("Dim a(2) As Integer = {1}\nDim b(2) As Integer = a"), Codes { ErrorCode::SyntaxError });
    EXPECT_EQ(codes("Dim a(2) As Integer = {1}\nDim b() As Integer = a"), Codes { ErrorCode::SyntaxError });
}

TEST(ScriptCheckerTests, Jumps) {
    EXPECT_EQ(check("Exit For"), "1,1: 'Exit For' is outside of a 'For'\n");
    EXPECT_EQ(codes("While 1\nContinue Do\nWend"), Codes { ErrorCode::MisplacedStatement });
    EXPECT_EQ(codes("For i As Integer = 1 To 2\nWhile 1\nSelect Case 1\nCase 1\nExit For\nEnd Select\nWend\nNext"), kNone);
    EXPECT_EQ(codes("Exit Select"), Codes { ErrorCode::MisplacedStatement });
}

TEST(ScriptCheckerTests, Returns) {
    EXPECT_EQ(codes("Return"), Codes { ErrorCode::MisplacedStatement });
    EXPECT_EQ(codes("Exit Sub"), Codes { ErrorCode::MisplacedStatement });
    EXPECT_EQ(codes("Sub A\nReturn 5\nEnd Sub"), Codes { ErrorCode::MisplacedStatement });
    EXPECT_EQ(codes("Sub A\nExit Function\nEnd Sub"), Codes { ErrorCode::MisplacedStatement });
    EXPECT_EQ(codes("Function A() As Integer\nReturn\nEnd Function"), Codes { ErrorCode::MisplacedStatement });
    EXPECT_EQ(codes("Function A() As Integer\nExit Sub\nEnd Function"), Codes { ErrorCode::MisplacedStatement });
    EXPECT_EQ(check("Function A() As Integer\nReturn \"x\"\nEnd Function"), "2,8: The result of 'A' has to be Integer, not String\n");
    EXPECT_EQ(check("Function A() As Integer\nA = 5\nEnd Function"), "2,1: Use 'Return' or 'Function =' for the result\n");
    EXPECT_EQ(check("Sub A : End Sub\nA = 5"), "2,1: 'A' is a procedure and can't be changed\n");
}

// ---------------------------------------------------------------------------
// Records
// ---------------------------------------------------------------------------

TEST(ScriptCheckerTests, Records) {
    constexpr auto type = "Type Asset\nsource As String\ntags(Any) As String\nEnd Type\nDim asset As Asset\n";
    EXPECT_EQ(check(std::string { type } + "asset.sorce = \"a\""), "6,7: Asset has no field 'sorce'\n");
    EXPECT_EQ(codes(std::string { type } + "asset.source = 5"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes(std::string { type } + "Print asset"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes(std::string { type } + "Dim b As Asset\nPrint asset = b"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes(std::string { type } + "asset.tags.x = 5"), Codes { ErrorCode::WrongUse });
    EXPECT_EQ(codes(std::string { type } + "Print asset.source.x"), Codes { ErrorCode::WrongUse });
    EXPECT_EQ(codes(std::string { type } + "ReDim asset.tags(4)\nErase asset.tags\nReDim asset.source(4)"), Codes { ErrorCode::WrongUse });
    EXPECT_EQ(codes(std::string { type } + "Dim list(3) As Asset\nlist.source = \"\""), Codes { ErrorCode::WrongUse });
    EXPECT_EQ(codes("Type A\nx As Integer\nEnd Type\nType B\nx As Integer\nEnd Type\nDim p As A, q As B\np = q"), Codes { ErrorCode::TypeMismatch });
}

TEST(ScriptCheckerTests, RefusedRecords) {
    EXPECT_EQ(check("Type Node\nnext As Node\nEnd Type"), "2,9: A Type can't contain itself\n");
    EXPECT_EQ(codes("Type A\nb As B\nEnd Type\nType B\nx As Integer\nEnd Type"), Codes { ErrorCode::UnknownName });
    EXPECT_EQ(codes("Type A\nx As Integer\nX As String\nEnd Type"), Codes { ErrorCode::DuplicateName });
    EXPECT_EQ(codes("Type A\nx As Integer\nEnd Type\nType a\nx As Integer\nEnd Type"), Codes { ErrorCode::DuplicateName });
    EXPECT_EQ(codes("Type A\nx(Len(\"a\")) As Integer\nEnd Type"), Codes { ErrorCode::NotConstant });
    EXPECT_EQ(codes("Type A\nx(5 To 1) As Integer\nEnd Type"), Codes { ErrorCode::InvalidBounds });
    EXPECT_EQ(codes("Type A\nx(100000000) As Integer\nEnd Type"), Codes { ErrorCode::InvalidBounds });
    EXPECT_EQ(codes("Type A\nx(9999) As Integer\nEnd Type\nType B\ny(9999) As A\nEnd Type"), Codes { ErrorCode::InvalidBounds });
    EXPECT_EQ(codes("Const n = 3\nType A\nx(n) As Integer\nEnd Type"), kNone);
}

TEST(ScriptCheckerTests, RecordsNestedTooDeeply) {
    std::string source = "Type T0\nx As Integer\nEnd Type\n";
    for (int index = 1; index < 5000; index++) {
        source += "Type T" + std::to_string(index) + "\nx As T" + std::to_string(index - 1) + "\nEnd Type\n";
    }
    EXPECT_EQ(codes(source).front(), ErrorCode::NestedTooDeeply);
    EXPECT_EQ(codes(source.substr(0, source.find("Type T50\n")) + "Dim v As T49 : Dim w As T49 = v"), kNone);
}

// ---------------------------------------------------------------------------
// Calls
// ---------------------------------------------------------------------------

TEST(ScriptCheckerTests, Arguments) {
    constexpr auto subs = "Sub A(n As Integer, s As String = \"x\") : End Sub\n";
    EXPECT_EQ(codes(std::string { subs } + "A 1\nA 1.5, \"y\"\nA(True)"), kNone);
    EXPECT_EQ(check(std::string { subs } + "A \"x\""), "2,3: Argument 'n' of 'A' has to be Integer, not String\n");
    EXPECT_EQ(check(std::string { subs } + "A"), "2,1: 'A' needs at least 1 argument, found 0\n");
    EXPECT_EQ(check(std::string { subs } + "A 1, \"\", 3"), "2,1: 'A' needs at most 2 arguments, found 3\n");
    EXPECT_EQ(check(std::string { subs } + "Print A(1)"), "2,7: A Sub has no result\n");
    EXPECT_EQ(codes("Sub B(n As Integer = 1, s As String) : End Sub"), Codes { ErrorCode::SyntaxError });
    EXPECT_EQ(codes("Sub B(n As Integer = Len(\"\")) : End Sub"), Codes { ErrorCode::NotConstant });
    EXPECT_EQ(codes("Sub B(ByVal a() As Integer) : End Sub"), Codes { ErrorCode::Unsupported });
}

TEST(ScriptCheckerTests, ArgumentsByReference) {
    constexpr auto subs = "Sub A(ByRef n As Integer) : End Sub\nDim i As Integer, d As Double, list(3) As Double\n";
    EXPECT_EQ(codes(std::string { subs } + "A i\nA 5\nA 5.5\nA i + 1"), kNone);
    EXPECT_EQ(check(std::string { subs } + "A d"), "3,3: Argument 'n' of 'A' is passed by reference and has to be Integer, not Double\n");
    EXPECT_EQ(codes(std::string { subs } + "A list(1)"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Sub B(list() As Integer) : End Sub\nDim x(1) As Double\nB x()"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Sub B(list() As Integer) : End Sub\nDim x(1) As Integer\nB x()"), kNone);
}

/// Arrays are used as in FreeBASIC: through their elements, or with `()`.
TEST(ScriptCheckerTests, WholeArrays) {
    const auto withArray = [](const std::string_view source) { return check("Dim a(1) As String, b(1) As String\nSub S(list() As String) : End Sub\n" + std::string { source }); };
    EXPECT_EQ(withArray("a = b"), "3,1: 'a' is an array. Assign its elements one by one\n");
    EXPECT_EQ(withArray("a() = b()"), "3,1: 'a' is an array. Assign its elements one by one\n");
    EXPECT_EQ(withArray("Print a"), "3,7: 'a' is an array and needs an index here\n");
    EXPECT_EQ(withArray("Print a()"), "3,7: 'a' is an array and needs an index here\n");
    EXPECT_NE(withArray("S a"), "");
    EXPECT_NE(withArray("Print Join(a, \"\")"), "");
    EXPECT_NE(withArray("Print UBound(a())"), "");
    EXPECT_NE(withArray("Erase a()"), "");
    EXPECT_EQ(withArray("S a() : S(b()) : Print Join(a(), \"\"); UBound(a) : Erase a"), "");
    EXPECT_EQ(codes("Function F() As String()\nEnd Function").empty(), false);
}

TEST(ScriptCheckerTests, FileStatements) {
    EXPECT_EQ(codes("Open 5 For Input As #1"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Open \"a\" For Input As #\"x\""), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Print #\"x\", 1"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Dim a(1) As String\nPrint #1, a"), Codes { ErrorCode::WrongUse });
    EXPECT_EQ(check("Type T\nx As Integer\nEnd Type\nDim v As T\nPrint #1, v"), "5,11: 'Print #' can't use T\n");
    EXPECT_EQ(codes("Const n = 1\nInput #1, n").size(), 1U);
    EXPECT_EQ(codes("Dim n As Integer\nLine Input #1, n"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Dim a(1) As String\nInput #1, a(0), a(1) : Line Input #1, a(0)"), kNone);
    EXPECT_EQ(codes("Put #1, , 5").size(), 1U); // FreeBASIC refuses it as well.
    EXPECT_EQ(codes("Dim n As Integer\nPut #1, , n : Put #1, , \"text\" : Get #1, 5, n"), kNone);
    EXPECT_EQ(codes("Dim n(1) As Integer, s(1) As String\nPut #1, , n() : Get #1, , n()"), kNone);
    EXPECT_EQ(codes("Dim s(1) As String\nPut #1, , s()").size(), 1U);
    EXPECT_EQ(codes("Dim n As Integer = Open(\"a\" For Input As #1) + Close(1) + Seek(1)"), kNone);

    // A host decides whether scripts can use files.
    auto environment = std::make_shared<Environment>();
    EXPECT_EQ(check("Open \"a\" For Input As #1\nPrint #1, 5\nClose", environment), "1,1: 'Open' can't be used in this script\n2,1: 'Print #' can't be used in this script\n3,1: 'Close' can't be used in this script\n");
}

TEST(ScriptCheckerTests, HostCalls) {
    EXPECT_EQ(check("Print Left(\"abc\")"), "1,7: 'Left' needs 2 arguments, found 1\n");
    EXPECT_EQ(codes("Print Mid(5, 1)"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Left(\"abc\", 1)"), kNone);
    EXPECT_EQ(codes("Print Left"), Codes { ErrorCode::ArgumentCount });
    EXPECT_EQ(codes("Dim a As String\nSplit \"a,b\", \",\", a"), Codes { ErrorCode::TypeMismatch });
}

TEST(ScriptCheckerTests, AllErrorsInOrder) {
    EXPECT_EQ(codes("Print x\nDim n As Integer = \"\"\nPrint 1 +\nIf 1 Then\n"), (Codes { ErrorCode::UnknownName, ErrorCode::TypeMismatch, ErrorCode::SyntaxError, ErrorCode::MissingEnd }));
    EXPECT_EQ(check("Print 1\nPrint 2\nPrint y\n\n\n\n\n\nPrint z"), "3,7: Unknown name 'y'\n9,7: Unknown name 'z'\n");
}

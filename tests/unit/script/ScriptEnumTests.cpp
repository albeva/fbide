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

/// Output of a script after `Enum Mode`, whose members are 0, 5 and 6.
auto withMode(const std::string& source) -> std::string {
    return run("Enum Mode\nFast\nSafe = 5\nSlow\nEnd Enum\n" + source);
}

} // namespace

// ---------------------------------------------------------------------------
// Declarations
// ---------------------------------------------------------------------------

TEST(ScriptEnumTests, Values) {
    EXPECT_EQ(withMode("Print Fast; Safe; Slow; Mode.Fast; mode.slow"), " 0 5 6 0 6\n");
    EXPECT_EQ(run("Enum Bits\nOne = 1 Shl 0\nTwo = 1 Shl 1\nBoth = One Or Bits.Two\nNext1\nEnd Enum\nPrint Both; Next1"), " 3 4\n");
    EXPECT_EQ(run("Const Start = 10\nEnum A\nX = Start\nY = X * 2.26\nZ = True\nEnd Enum\nConst Last = Y + 1\nPrint X; Y; Z; Last"), " 10 23-1 24\n");
    EXPECT_EQ(run("Enum A\nTop = 9223372036854775807\nWrapped\nEnd Enum\nPrint Wrapped"), "-9223372036854775808\n");
}

TEST(ScriptEnumTests, Separators) {
    EXPECT_EQ(run("Enum A : X : Y = 4 : Z : End Enum\nPrint X; Y; Z"), " 0 4 5\n");
    EXPECT_EQ(run("Enum A\nX, Y = 4, Z\nW,\nV\n\n' comment\nU ' comment\nEnd Enum\nPrint X; Y; Z; W; V; U"), " 0 4 5 6 7 8\n");
    EXPECT_EQ(codes("Enum A\nX,, Y\nEnd Enum"), Codes { ErrorCode::SyntaxError });
    EXPECT_EQ(codes("Enum A\n, X\nEnd Enum"), Codes { ErrorCode::SyntaxError });
    EXPECT_EQ(codes("Enum A\nX Y\nEnd Enum"), Codes { ErrorCode::SyntaxError });
}

TEST(ScriptEnumTests, WithoutName) {
    EXPECT_EQ(run("Enum\nX = 3\nY\nEnd Enum\nPrint X; Y"), " 3 4\n");
    EXPECT_EQ(run("Enum Explicit\nX = 3\nEnd Enum\nPrint X"), " 3\n");
}

TEST(ScriptEnumTests, Explicit) {
    EXPECT_EQ(run("Enum Mode Explicit\nFast = 2\nSafe = Fast + 1\nEnd Enum\nPrint Mode.Safe"), " 3\n");
    EXPECT_EQ(check("Enum Mode Explicit\nFast\nEnd Enum\nPrint Fast"), "4,7: Unknown name 'Fast'\n");
}

TEST(ScriptEnumTests, UsedAboveItsDeclaration) {
    EXPECT_EQ(run("Print Safe; Mode.Safe\nShow Safe\nEnum Mode\nFast\nSafe\nEnd Enum\nSub Show(m As Mode)\nPrint m\nEnd Sub"), " 1 1\n 1\n");
}

TEST(ScriptEnumTests, WordsAsMembers) {
    EXPECT_EQ(run("Enum Action Explicit\nOpen\nClose\nPrint\nGet\nLine\nErr\nEnd Enum\nPrint Action.Open; Action.Close; Action.Line; Action.Err"), " 0 1 4 5\n");
    EXPECT_EQ(check("Enum Action\nIf\nEnd Enum"), "2,1: 'If' is a word of the language, use another name\n");
}

TEST(ScriptEnumTests, WrongDeclarations) {
    EXPECT_EQ(check("Enum A\nEnd Enum"), "1,1: An Enum needs at least one name\n");
    EXPECT_EQ(check("Enum A\nX"), "2,2: Missing 'End Enum' for the 'Enum' in line 1\n");
    EXPECT_EQ(check("Dim n As Integer\nEnum A\nX = n\nEnd Enum\nPrint X"), "3,5: Unknown name 'n'\n");
    EXPECT_EQ(codes("Enum A\nX = \"a\"\nEnd Enum\nPrint X"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(codes("Enum A\nX = Y\nY\nEnd Enum"), Codes { ErrorCode::UnknownName });
    EXPECT_EQ(codes("Enum A\nX\nx\nEnd Enum"), Codes { ErrorCode::DuplicateName });
    EXPECT_EQ(codes("Enum A As Integer\nX\nEnd Enum"), Codes { ErrorCode::SyntaxError });
    EXPECT_EQ(codes("Enum Explicit A\nX\nEnd Enum"), Codes { ErrorCode::SyntaxError });
    EXPECT_EQ(check("Sub S\nEnum A\nX\nEnd Enum\nPrint X\nEnd Sub"), "2,1: An Enum has to be outside of procedures and blocks\n");
    EXPECT_EQ(codes("If True Then\nEnum A\nX\nEnd Enum\nEnd If"), Codes { ErrorCode::MisplacedStatement });
}

TEST(ScriptEnumTests, MistakesAreReportedOnce) {
    EXPECT_EQ(check("Enum A\nX\nY Z\nW\nEnd Enum\nPrint W"), "3,3: Expected the end of the line, found 'Z'\n");
    EXPECT_EQ(check("Enum A\nX\nPrint \"forgot the end\"\nPrint 2"), "3,1: Expected a name or 'End Enum', found 'Print'\n");
    EXPECT_EQ(check("Enum A\nX\nIf True Then\nPrint 2\nEnd If"), "3,1: Expected a name or 'End Enum', found 'If'\n");
    EXPECT_EQ(check("Enum A\nX\nSub S\nPrint X\nEnd Sub"), "3,1: Missing 'End Enum' for the 'Enum' in line 1\n");
}

// ---------------------------------------------------------------------------
// As a type
// ---------------------------------------------------------------------------

TEST(ScriptEnumTests, AsType) {
    EXPECT_EQ(withMode("Dim m As Mode\nPrint m\nm = Slow\nPrint m\nm = 77\nPrint m + 1"), " 0\n 6\n 78\n");
    EXPECT_EQ(withMode("Dim list(2) As Mode = {Fast, Safe, Slow}\nPrint list(1)\nFor m As Mode = Fast To Safe Step 5\nPrint m\nNext"), " 5\n 0\n 5\n");
    EXPECT_EQ(withMode("Type Task\nmode As Mode\nEnd Type\nDim t As Task\nt.mode = Mode.Safe\nPrint t.mode"), " 5\n");
    EXPECT_EQ(withMode("Function Other(m As Mode = Safe) As Mode\nReturn IIf(m = Safe, Slow, Fast)\nEnd Function\nPrint Other(); Other(Slow)"), " 6 0\n");
    EXPECT_EQ(withMode("Sub Change(ByRef m As Mode)\nm = Slow\nEnd Sub\nDim n As Integer\nChange n\nPrint n"), " 6\n");
    EXPECT_EQ(withMode("Const Best As Mode = Safe\nPrint Best"), " 5\n");
}

// ---------------------------------------------------------------------------
// Names
// ---------------------------------------------------------------------------

TEST(ScriptEnumTests, SameMemberTwice) {
    const std::string enums = "Enum Color\nRed\nOrange = 7\nEnd Enum\nEnum Fruit\nApple\nPear\nOrange\nEnd Enum\n";
    EXPECT_EQ(run(enums + "Print Color.Orange; Fruit.Orange; Red; Pear"), " 7 2 0 1\n");
    EXPECT_EQ(check(enums + "Print Orange"), "10,7: 'Orange' can be 'Color.Orange' or 'Fruit.Orange', write one of these\n");
}

TEST(ScriptEnumTests, OtherNamesWin) {
    EXPECT_EQ(withMode("Dim fast As Integer = 9\nPrint fast; Mode.Fast"), " 9 0\n");
    EXPECT_EQ(withMode("Const Fast = 9\nPrint Fast; Mode.Fast"), " 9 0\n");
    EXPECT_EQ(withMode("Sub Fast\nPrint \"sub\"\nEnd Sub\nFast\nPrint Mode.Fast"), "sub\n 0\n");
    EXPECT_EQ(run("Enum Side\nRight = 5\nEnd Enum\nPrint Right(\"abc\", 1); Side.Right"), "c 5\n");
}

TEST(ScriptEnumTests, NameOfTheEnumAgain) {
    EXPECT_EQ(withMode("Sub Build(mode As Mode)\nPrint mode\nEnd Sub\nBuild Safe"), " 5\n");
    EXPECT_EQ(withMode("Sub Build\nDim mode As Mode = Safe\nPrint mode\nEnd Sub\nBuild"), " 5\n");
    for (const std::string other : { "Dim Mode As Integer", "Const Mode = 1", "Sub Mode\nEnd Sub", "Type Mode\nn As Integer\nEnd Type", "Enum Mode\nA\nEnd Enum", "Namespace Mode\nDim n As Integer\nEnd Namespace" }) {
        EXPECT_EQ(codes("Enum Mode\nFast\nEnd Enum\n" + other), Codes { ErrorCode::DuplicateName }) << other;
        EXPECT_EQ(codes(other + "\nEnum Mode\nFast\nEnd Enum"), Codes { ErrorCode::DuplicateName }) << other;
    }
}

TEST(ScriptEnumTests, WrongUse) {
    EXPECT_EQ(check("Enum Mode\nFast\nEnd Enum\nPrint Mode"), "4,7: 'Mode' is an Enum. Write a name in it, as in 'Mode.Name'\n");
    EXPECT_EQ(check("Enum Mode\nFast\nEnd Enum\nUsing Mode"), "4,7: 'Mode' is an Enum, not a namespace\n");
    EXPECT_EQ(codes("Enum Mode\nFast\nEnd Enum\nFast = 5"), Codes { ErrorCode::NotAssignable });
    EXPECT_EQ(codes("Enum Mode\nFast\nEnd Enum\nMode.Fast = 5"), Codes { ErrorCode::NotAssignable });
    EXPECT_EQ(codes("Enum Mode\nFast\nEnd Enum\nPrint Mode.Slow"), Codes { ErrorCode::UnknownName });
    EXPECT_EQ(codes("Enum Mode\nFast\nEnd Enum\nDim m As Mode\nPrint m.Fast"), Codes { ErrorCode::WrongUse });
}

TEST(ScriptEnumTests, InANamespace) {
    const std::string space = "Namespace Build\nEnum Mode\nFast\nSafe = 5\nEnd Enum\nDim current As Mode = Safe\nSub Show(m As Mode)\nPrint m\nEnd Sub\nEnd Namespace\n";
    EXPECT_EQ(run(space + "Print Build.Safe; Build.Mode.Safe; Build.current\nBuild.Show Build.Safe\nDim m As Build.Mode = Build.Safe\nPrint m"), " 5 5 5\n 5\n 5\n");
    EXPECT_EQ(run(space + "Using Build\nPrint Safe; Mode.Safe\nDim m As Mode\nPrint m"), " 5 5\n 0\n");
    EXPECT_EQ(codes(space + "Print Safe"), Codes { ErrorCode::UnknownName });
    EXPECT_EQ(run("Enum Mode\nFast\nEnd Enum\nNamespace N\nEnum Mode\nSlow = 7\nEnd Enum\nSub Show\nPrint Slow; Mode.Slow; Fast; ..Mode.Fast; ..Fast\nEnd Sub\nEnd Namespace\nN.Show"), " 7 7 0 0 0\n");
}

// ---------------------------------------------------------------------------
// Select Case
// ---------------------------------------------------------------------------

TEST(ScriptEnumTests, SelectCase) {
    const std::string sub = "Sub Show(m As Mode)\nSelect Case m\nCase Fast, Mode.Safe\nPrint \"one of two\"\nCase Is > Safe\nPrint \"more\"\nCase Else\nPrint \"else\"\nEnd Select\nEnd Sub\n";
    EXPECT_EQ(withMode(sub + "Show Fast\nShow Safe\nShow Slow\nShow -1"), "one of two\none of two\nmore\nelse\n");
}

TEST(ScriptEnumTests, SelectCaseWithTextsAndConstants) {
    const std::string sub = "Const Release = \"release\"\nSub Show(what As String)\nSelect Case LCase(what)\nCase \"debug\"\nPrint 1;\nCase Release, \"dist\"\nPrint 2;\nCase \"a\" To \"c\"\nPrint 3;\nCase Else\nPrint 4;\nEnd Select\nEnd Sub\n";
    EXPECT_EQ(run(sub + "Show \"Debug\"\nShow \"Release\"\nShow \"dist\"\nShow \"bcd\"\nShow \"x\""), " 1 2 2 3 4");
}

TEST(ScriptEnumTests, SelectCaseAsConst) {
    const std::string sub = "Sub Show(n As Integer)\nSelect Case As Const n\nCase Fast, 2 To 4\nPrint \"a\";\nCase Mode.Safe, -3 To -1\nPrint \"b\";\nCase Else\nPrint \"else\";\nEnd Select\nEnd Sub\n";
    EXPECT_EQ(withMode(sub + "For n As Integer = -4 To 6\nShow n\nNext"), "elsebbbaelseaaabelse");
    EXPECT_EQ(run("Select Case As Const 5 > 3\nCase True\nPrint \"yes\"\nEnd Select"), "yes\n");
}

TEST(ScriptEnumTests, WrongSelectCaseAsConst) {
    const auto messages = [](const std::string& cases, const std::string& value = "n") { return check("Dim n As Integer = 1\nSelect Case As Const " + value + "\n" + cases + "\nEnd Select"); };
    EXPECT_EQ(messages("Case 1 To 5\nCase 4"), "4,6: '4' is already in another 'Case'\n");
    EXPECT_EQ(messages("Case 4\nCase 1 To 5"), "4,6: '1 To 5' is already in another 'Case'\n");
    EXPECT_EQ(messages("Case 1, 1"), "3,9: '1' is already in another 'Case'\n");
    EXPECT_EQ(messages("Case 5 To 1"), "3,6: There are no values in '5 To 1'\n");
    EXPECT_EQ(messages("Case n"), "3,6: A value of 'Select Case As Const' has to be a constant\n");
    EXPECT_EQ(messages("Case Is > 3"), "3,6: 'Is' can't be used in 'Select Case As Const'\n");
    EXPECT_EQ(messages("Case 1", "\"a\""), "2,22: 'Select Case As Const' needs an Integer, not String\n");
    EXPECT_EQ(messages("Case 1", "1.5"), "2,22: 'Select Case As Const' needs an Integer, not Double\n");
    EXPECT_EQ(codes("Select Case As Const 1\nCase \"a\"\nEnd Select"), Codes { ErrorCode::TypeMismatch });
    EXPECT_EQ(messages("Case 1 To 5\nCase 6\nCase 7 To 9\nCase 0\nCase -5 To -1"), "");
}

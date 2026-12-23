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
// Labels
// ---------------------------------------------------------------------------

TEST(ScriptJumpTests, Repeats) {
    EXPECT_EQ(run("Dim n As Integer\nagain:\nn += 1\nIf n < 3 Then Goto again\nPrint n"), " 3\n");
    EXPECT_EQ(run("Dim n As Integer\nagain: n += 1 : If n < 3 Goto again\nPrint n"), " 3\n");
    EXPECT_EQ(run("Dim n As Integer\nAgain :\nn += 1\nIf n < 3 Then\nGoto AGAIN\nEnd If\nPrint n"), " 3\n");
}

TEST(ScriptJumpTests, SkipsForward) {
    EXPECT_EQ(run("Print 1\nGoto done\nPrint 2\ndone:\nPrint 3"), " 1\n 3\n");
    EXPECT_EQ(run("Print 1\nGoto done\nPrint 2\ndone:"), " 1\n");
}

TEST(ScriptJumpTests, IfWithoutThen) {
    EXPECT_EQ(run("For i As Integer = 1 To 2\nIf i = 1 Goto one Else Print \"other\"\nGoto after\none:\nPrint \"one\"\nafter:\nNext"), "one\nother\n");
    EXPECT_EQ(check("If 1 = 1 Print 5"), "1,10: Expected 'Then', found 'Print'\n");
    EXPECT_EQ(codes("If 1 = 2 Then\nPrint 1\nElseIf 1 = 1 Goto a\nEnd If\na:"), Codes { ErrorCode::SyntaxError });
}

TEST(ScriptJumpTests, LabelsHaveTheirOwnNames) {
    EXPECT_EQ(run("Dim done As Integer = 5\nGoto done\nPrint 1\ndone:\nPrint done"), " 5\n");
    EXPECT_EQ(run("Sub A\nGoto done\nPrint 1\ndone:\nPrint \"a\"\nEnd Sub\nA\nGoto done\nPrint 2\ndone:\nPrint \"main\""), "a\nmain\n");
}

TEST(ScriptJumpTests, CallThatLooksLikeALabel) {
    EXPECT_EQ(run("Sub Hello\nPrint \"hello\"\nEnd Sub\nHello:\nHello: Print 1"), "hello\nhello\n 1\n");
    EXPECT_EQ(run("Sub Hello\nPrint \"hello\"\nEnd Sub\nGoto hello\nPrint 1\nHello:\nPrint 2"), " 2\n");
}

TEST(ScriptJumpTests, UnusedLabel) {
    EXPECT_EQ(run("Print 1\nunused:\nPrint 2"), " 1\n 2\n");
}

TEST(ScriptJumpTests, WrongLabels) {
    EXPECT_EQ(check("Goto nowhere"), "1,6: Unknown label 'nowhere'\n");
    EXPECT_EQ(check("Sub A\nGoto done\nEnd Sub\nA\ndone:"), "2,6: The label 'done' is in another procedure. A jump has to stay in its own\n");
    EXPECT_EQ(check("Sub A\ndone:\nEnd Sub\nA\nGoto done"), "5,6: The label 'done' is in another procedure. A jump has to stay in its own\n");
    EXPECT_EQ(check("a:\nPrint 1\nA:"), "3,1: There is another label 'A' in this procedure\n");
    EXPECT_EQ(check("Goto 10"), "1,6: Scripts have no line numbers. Write a name, and the same name with ':' at the start of a line\n");
    EXPECT_EQ(codes("Goto"), Codes { ErrorCode::SyntaxError });
    EXPECT_EQ(codes("Goto next"), Codes { ErrorCode::SyntaxError });
    EXPECT_EQ(codes("Gosub a\na:"), Codes { ErrorCode::Unsupported });
    EXPECT_EQ(codes("Namespace A\na:\nEnd Namespace"), Codes { ErrorCode::MisplacedStatement });
}

TEST(ScriptJumpTests, LabelInABrokenLine) {
    // The label could have been in the line with the error.
    EXPECT_EQ(codes("Goto done\ndone Dim a As Integer"), Codes { ErrorCode::SyntaxError });
}

// ---------------------------------------------------------------------------
// Blocks
// ---------------------------------------------------------------------------

TEST(ScriptJumpTests, OutOfBlocks) {
    EXPECT_EQ(run("For i As Integer = 1 To 3\nFor j As Integer = 1 To 3\nIf i * j = 4 Goto found\nPrint i; j\nNext\nNext\nfound:\nPrint \"end\""), " 1 1\n 1 2\n 1 3\n 2 1\nend\n");
    EXPECT_EQ(run("Do\nWhile True\nSelect Case 1\nCase 1\nGoto out\nEnd Select\nWend\nLoop\nout:\nPrint \"end\""), "end\n");
    EXPECT_EQ(run("Function A() As Integer\nFor i As Integer = 1 To 3\nFunction = i\nIf i = 2 Goto out\nNext\nout:\nEnd Function\nPrint A()"), " 2\n");
}

TEST(ScriptJumpTests, IntoBlocks) {
    EXPECT_EQ(run("Goto inside\nIf False Then\nPrint 1\ninside:\nPrint 2\nElse\nPrint 3\nEnd If\nPrint 4"), " 2\n 4\n");
    EXPECT_EQ(run("Dim n As Integer = 5\nGoto inside\nSelect Case n\nCase 1\ninside:\nPrint \"in\"\nCase Else\nPrint \"else\"\nEnd Select"), "in\n");
    EXPECT_EQ(run("Dim n As Integer = 5\nGoto inside\nWhile n < 7\nPrint n\ninside:\nn += 1\nWend\nPrint \"end\""), " 6\nend\n");
}

TEST(ScriptJumpTests, IntoFor) {
    EXPECT_EQ(check("Goto inside\nFor i As Integer = 1 To 3\ninside:\nPrint i\nNext"), "1,6: The label 'inside' is in a 'For', where only a jump from inside of it can go\n");
    EXPECT_EQ(codes("Dim i As Integer\nFor i = 1 To 3\ninside:\nPrint i\nNext\nGoto inside"), Codes { ErrorCode::WrongUse });
    EXPECT_EQ(codes("On Error Goto inside\nFor i As Integer = 1 To 3\ninside:\nPrint i\nNext"), Codes { ErrorCode::WrongUse });
    EXPECT_EQ(run("For i As Integer = 1 To 3\nIf i = 2 Goto skip\nPrint i\nskip:\nNext"), " 1\n 3\n");
    EXPECT_EQ(run("For i As Integer = 1 To 2\nFor j As Integer = 1 To 9\nIf j = 2 Goto skip\nPrint i; j\nNext\nskip:\nNext"), " 1 1\n 2 1\n");
}

// ---------------------------------------------------------------------------
// Declarations
// ---------------------------------------------------------------------------

TEST(ScriptJumpTests, PastDeclarations) {
    const auto skip = [](const std::string& declaration) { return codes("Type Plain\nn As Integer\nEnd Type\nType Named\nname As String\nEnd Type\nGoto done\n" + declaration + "\ndone:\nPrint 1"); };
    const Codes refused { ErrorCode::WrongUse };
    EXPECT_EQ(skip("Dim n As Integer = 5"), kNone);
    EXPECT_EQ(skip("Var n = 5.5"), kNone);
    EXPECT_EQ(skip("Dim p As Plain"), kNone);
    EXPECT_EQ(skip("Const c = \"text\""), kNone);
    EXPECT_EQ(skip("Dim Shared s As String"), kNone);
    EXPECT_EQ(skip("If True Then\nDim s As String\nEnd If"), kNone);
    EXPECT_EQ(skip("Dim s As String"), refused);
    EXPECT_EQ(skip("Var s = \"text\""), refused);
    EXPECT_EQ(skip("Dim list(3) As Integer"), refused);
    EXPECT_EQ(skip("Dim list() As Integer"), refused);
    EXPECT_EQ(skip("Dim n As Named"), refused);
    EXPECT_EQ(check("Goto done\nDim s As String\ndone:"), "1,6: The jump to 'done' skips the declaration of 's'. Move it above the 'Goto'\n");
}

TEST(ScriptJumpTests, PastDeclarationsInTypes) {
    const auto skip = [](const std::string& field) { return codes("Type Inner\n" + field + "\nEnd Type\nType Outer\ni As Inner\nEnd Type\nGoto done\nDim o As Outer\ndone:"); };
    EXPECT_EQ(skip("list(3) As Integer"), kNone);
    EXPECT_EQ(skip("list(Any) As Integer"), Codes { ErrorCode::WrongUse });
    EXPECT_EQ(skip("list(3) As String"), Codes { ErrorCode::WrongUse });
}

TEST(ScriptJumpTests, BackPastDeclarations) {
    // The declaration runs again, so the variable is new.
    EXPECT_EQ(run("Dim round As Integer\nagain:\nDim s As String\nDim n As Integer\ns &= \"x\"\nn += 1\nround += 1\nIf round < 3 Goto again\nPrint s; n"), "x 1\n");
    EXPECT_EQ(codes("If True Then\nDim s As String\nGoto after\nEnd If\nafter:"), kNone);
    EXPECT_EQ(codes("Goto inside\nIf True Then\nDim s As String\ninside:\nEnd If"), Codes { ErrorCode::WrongUse });
}

TEST(ScriptJumpTests, SkippedNumberIsZero) {
    EXPECT_EQ(run("Goto done\nDim n As Integer = 5\nDim d As Double = 5\nDim b As Boolean = True\ndone:\nPrint n; d; b"), " 0 0false\n");
    EXPECT_EQ(run("Function A() As Integer\nGoto done\nDim n As Integer = 5\ndone:\nn += 1\nReturn n\nEnd Function\nPrint A(); A()"), " 1 1\n");
}

// ---------------------------------------------------------------------------
// Running
// ---------------------------------------------------------------------------

TEST(ScriptJumpTests, EndlessJumpCanBeCancelled) {
    std::atomic<bool> cancelled = false;
    const auto environment = makeEnvironment([&](Environment& env) {
        env.function("Stop", {}, [&] { cancelled = true; });
    });
    const auto outcome = runScript("Dim n As Integer\nagain:\nn += 1\nIf n = 5 Then Stop\nGoto again", environment, { .cancelled = &cancelled });
    EXPECT_TRUE(outcome.result.isCancelled) << outcome.output;
}

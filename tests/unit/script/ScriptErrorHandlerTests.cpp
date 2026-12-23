//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <fstream>
#include "ScriptFolderTest.hpp"

using namespace fbide::script;
using namespace fbide::script::test;

namespace {

using Codes = std::vector<ErrorCode>;

/// A script where `statement` in line 4 has an error, and what its handler prints.
auto caught(const std::string& statement) -> std::string {
    return "On Error Goto failed\nDim list(2) As Integer\nDim zero As Integer\n" + statement + "\nPrint \"not here\"\nEnd\nfailed:\nVar number = Err\nPrint number; Erl; \" \"; ErrorMessage()";
}

} // namespace

class ScriptErrorHandlerTests : public ScriptFolderTest {};

// ---------------------------------------------------------------------------
// One handler
// ---------------------------------------------------------------------------

TEST_F(ScriptErrorHandlerTests, AllErrorsOfARun) {
    EXPECT_EQ(run(caught("Open \"missing.txt\" For Input As #1")), " 2 4 Can't open 'missing.txt': no such file or folder\n");
    EXPECT_EQ(run(caught("Print list(5)")), " 6 4 Index 5 is outside of the bounds 0 To 2\n");
    EXPECT_EQ(run(caught("Print 1 \\ zero")), " 11 4 Integer division by zero\n");
    EXPECT_EQ(run(caught("Print 1 Mod zero")), " 11 4 Integer division by zero\n");
    EXPECT_EQ(run(caught("Kill \"missing.txt\"")).substr(0, 4), " 2 4");
    EXPECT_EQ(run(caught("MkDir \"a/b/c\"")).substr(0, 4), "-1 4");
    EXPECT_EQ(run(caught("Print ReadText(\"missing.txt\")")).substr(0, 4), " 1 4");
    EXPECT_EQ(run(caught("Print #5, \"x\"")).substr(0, 4), " 1 4");
    EXPECT_EQ(run(caught("Error 42")), " 42 4 Error 42\n");
    EXPECT_EQ(run(caught("End 700")).substr(0, 4), " 1 4");
}

TEST_F(ScriptErrorHandlerTests, NoErrorNoHandler) {
    EXPECT_EQ(run("On Error Goto failed\nPrint 1\nEnd\nfailed:\nPrint 2"), " 1\n");
    EXPECT_EQ(run("On Error Goto 0\nPrint 1"), " 1\n");
    EXPECT_EQ(run("Print Err; Erl; ErrorMessage()"), " 0 0\n");
}

TEST_F(ScriptErrorHandlerTests, ResultThatIsUsedIsNoError) {
    EXPECT_EQ(run("On Error Goto failed\nIf Open(\"missing.txt\" For Input As #1) <> 0 Then\nVar number = Err\nPrint number; Erl; \" \"; ErrorMessage()\nEnd If\nEnd\nfailed:\nPrint \"handler\""),
        " 2 0 Can't open 'missing.txt': no such file or folder\n");
}

TEST_F(ScriptErrorHandlerTests, TurnedOff) {
    EXPECT_EQ(run("On Error Goto failed\nOn Error Goto 0\nError 5\nEnd\nfailed:\nPrint \"handler\""), "error 3: Error 5 (illegal resume)\n");
}

TEST_F(ScriptErrorHandlerTests, LastHandlerCounts) {
    EXPECT_EQ(run("On Error Goto one\nOn Error Goto two\nError 5\nEnd\none:\nPrint 1\nEnd\ntwo:\nPrint 2"), " 2\n");
}

TEST_F(ScriptErrorHandlerTests, StaysActive) {
    EXPECT_EQ(run("Dim n As Integer\nOn Error Goto failed\nError 5\nfailed:\nn += 1\nPrint n\nIf n < 4 Then Error 6\nPrint \"end\""), " 1\n 2\n 3\n 4\nend\n");
    EXPECT_EQ(run("On Error Goto failed\nError 5\nfailed:\nOn Error Goto 0\nError 6"), "error 5: Error 6 (out of bounds array access)\n");
}

TEST_F(ScriptErrorHandlerTests, TryingAgain) {
    EXPECT_EQ(run("Dim tries As Integer\nOn Error Goto failed\nagain:\nOpen \"a.txt\" For Input As #1\nDim line1 As Integer\nPrint \"open after\"; tries\nEnd\nfailed:\ntries += 1\nWriteText \"a.txt\", \"x\"\nGoto again"), "open after 1\n");
}

TEST_F(ScriptErrorHandlerTests, InTheMiddleOfAnExpression) {
    // Values and references that were on the stacks are gone.
    const auto source = "Type Item\nnames(2) As String\nEnd Type\nDim items(2) As Item\nDim n As Integer = 7\nDim zero As Integer\nDim rounds As Integer\nOn Error Goto failed\nagain:\n"
                        "items(1).names(1) &= \"a\" & Str(1 + (2 * n) \\ zero)\nfailed:\nrounds += 1\nIf rounds < 500 Goto again\nPrint n; rounds; items(1).names(1); \"|\"";
    EXPECT_EQ(run(source), " 7 500|\n");
}

TEST_F(ScriptErrorHandlerTests, InALoop) {
    EXPECT_EQ(run("Dim list(2) As Integer\nFor i As Integer = 1 To 4\nOn Error Goto skip\nlist(i) = i\nPrint i\nskip:\nNext\nPrint \"end\""), " 1\n 2\nend\n");
}

TEST_F(ScriptErrorHandlerTests, VariablesKeepTheirValues) {
    EXPECT_EQ(run("On Error Goto failed\nDim a As String = \"set\"\nDim list(1 To 2) As Integer = {5, 6}\nError 5\nDim b As String = \"not set\"\nDim late(3) As Integer\nfailed:\nPrint a; list(2); \"[\"; b; \"]\"; UBound(late)"), "set 6[]-1\n");
}

TEST_F(ScriptErrorHandlerTests, FailAndCancelStopTheScript) {
    EXPECT_EQ(run("On Error Goto failed\nFail \"stop\"\nfailed:\nPrint \"handler\""), "error 2: stop\n");
    EXPECT_EQ(run("On Error Goto failed\nError 5\nfailed:\nFail \"can't go on: \" & ErrorMessage()"), "error 4: can't go on: Error 5 (illegal resume)\n");

    std::atomic<bool> cancelled = false;
    std::int64_t rounds = 0;
    const auto environment = makeEnvironment([&](Environment& env) {
        env.function("Count", {}, [&] { cancelled = ++rounds == 10; });
    });
    const auto outcome = runScript("On Error Goto failed\nfailed:\nCount\nError 5", environment, { .cancelled = &cancelled });
    EXPECT_TRUE(outcome.result.isCancelled) << outcome.output;
    EXPECT_EQ(rounds, 10);
}

TEST_F(ScriptErrorHandlerTests, ExceptionOfTheHost) {
    const auto environment = makeEnvironment([](Environment& env) {
        env.function("Break", {}, [] { throw std::runtime_error("broken"); });
    });
    EXPECT_EQ(runScript("On Error Goto failed\nBreak\nfailed:\nPrint Err; ErrorMessage()", environment).output, " 1broken\n");
}

// ---------------------------------------------------------------------------
// Procedures
// ---------------------------------------------------------------------------

TEST_F(ScriptErrorHandlerTests, ErrorInACalledProcedure) {
    EXPECT_EQ(run("On Error Goto failed\nPrint 1 + Half(5, 0)\nEnd\nfailed:\nVar number = Err\nPrint number; Erl\nEnd\n"
                  "Function Half(n As Integer, zero As Integer) As Integer\nReturn Deeper(n, zero)\nEnd Function\n"
                  "Function Deeper(n As Integer, zero As Integer) As Integer\nReturn n \\ zero\nEnd Function"),
        " 11 12\n");
}

TEST_F(ScriptErrorHandlerTests, ErrorWithArgumentsByReference) {
    EXPECT_EQ(run("Dim names(2) As String\nDim rounds As Integer\nOn Error Goto failed\nagain:\nChange names(1), names(2)\nEnd\nfailed:\nrounds += 1\nIf rounds < 100 Goto again\nPrint names(1); names(2); rounds\nEnd\n"
                  "Sub Change(ByRef a As String, ByRef b As String)\na = \"a\"\nb = \"b\"\nDim empty() As Integer\nempty(1) = 5\nEnd Sub"),
        "ab 100\n");
}

TEST_F(ScriptErrorHandlerTests, HandlerInAProcedure) {
    EXPECT_EQ(run("Print Size(\"missing.txt\"); Size(\"other.txt\")\nFunction Size(path As String) As Integer\nOn Local Error Goto failed\nFunction = 5\nOpen path For Input As #1\nReturn 1\nfailed:\nEnd Function"), " 5 5\n");
}

TEST_F(ScriptErrorHandlerTests, LocalHandlerEndsWithItsProcedure) {
    const std::string sub = "\nEnd\nfailed:\nPrint \"main\"\nEnd\nSub Try\nOn Local Error Goto failed\nError 5\nfailed:\nPrint \"sub\"\nEnd Sub";
    EXPECT_EQ(run("On Error Goto failed\nTry\nError 6" + sub), "sub\nmain\n");
    EXPECT_EQ(run("Try\nError 6" + sub), "sub\nerror 2: Error 6 (out of bounds array access)\n");
    // Also when it is turned off in between.
    EXPECT_EQ(run("On Error Goto failed\nTry\nError 6\nEnd\nfailed:\nPrint \"main\"\nEnd\nSub Try\nOn Local Error Goto failed\nOn Error Goto 0\nExit Sub\nfailed:\nEnd Sub"), "main\n");
    EXPECT_EQ(run("On Error Goto failed\nTry\nError 6\nEnd\nfailed:\nPrint \"main\"\nEnd\nSub Try\nOn Local Error Goto 0\nEnd Sub"), "main\n");
}

TEST_F(ScriptErrorHandlerTests, HandlerWithoutLocal) {
    // Turning it off counts for the callers too, as in FreeBASIC.
    EXPECT_EQ(run("On Error Goto failed\nTry\nError 6\nEnd\nfailed:\nPrint \"main\"\nEnd\nSub Try\nOn Error Goto 0\nEnd Sub"), "error 3: Error 6 (out of bounds array access)\n");
    EXPECT_EQ(run("On Error Goto failed\nTry\nError 6\nEnd\nfailed:\nPrint \"main\"\nEnd\nSub Try\nOn Error Goto 0\nOn Local Error Goto failed\nfailed:\nEnd Sub"), "error 3: Error 6 (out of bounds array access)\n");
    // A handler in a procedure that has ended is never used.
    EXPECT_EQ(run("On Error Goto failed\nTry\nError 6\nEnd\nfailed:\nPrint \"main\"\nEnd\nSub Try\nOn Error Goto failed\nExit Sub\nfailed:\nPrint \"sub\"\nEnd Sub"), "main\n");
    EXPECT_EQ(run("On Error Goto failed\nTry\nError 6\nEnd\nfailed:\nPrint \"main\"\nEnd\nSub Try\nOn Error Goto failed\nOn Local Error Goto failed\nExit Sub\nfailed:\nPrint \"sub\"\nEnd Sub"), "main\n");
}

TEST_F(ScriptErrorHandlerTests, HandlersInNestedCalls) {
    const std::string procedures = "\nSub Outer\nOn Local Error Goto failed\nInner\nPrint \"after inner\"\nError 7\nExit Sub\nfailed:\nPrint \"outer\"; Erl\nEnd Sub\n"
                                   "Sub Inner\nOn Local Error Goto failed\nDeepest\nExit Sub\nfailed:\nPrint \"inner\"; Erl\nEnd Sub\nSub Deepest\nError 5\nEnd Sub";
    EXPECT_EQ(run("On Error Goto failed\nOuter\nError 9\nEnd\nfailed:\nPrint \"main\"; Erl\nEnd" + procedures), "inner 25\nafter inner\nouter 12\nmain 3\n");
}

TEST_F(ScriptErrorHandlerTests, RecursionWithoutEnd) {
    EXPECT_EQ(run("Dim n As Integer\nOn Error Goto failed\nEndless\nEnd\nfailed:\nn += 1\nVar number = Err\nPrint number\nIf n < 2 Then Endless\nEnd\nSub Endless\nEndless\nEnd Sub"), " 4\n 4\n");
}

// ---------------------------------------------------------------------------
// Err
// ---------------------------------------------------------------------------

TEST_F(ScriptErrorHandlerTests, AssigningErr) {
    EXPECT_EQ(run("Err = 5 : Print Err; Err"), " 5 0\n");
    EXPECT_EQ(run("err = 2.6\nVar n = Err()\nPrint n"), " 3\n");
    EXPECT_EQ(check("Err = \"a\""), "1,7: Argument 'number' of 'Err =' has to be Integer, not String\n");
    EXPECT_EQ(codes("Err += 1"), Codes { ErrorCode::SyntaxError });
    EXPECT_EQ(codes("Erl = 1"), Codes { ErrorCode::NotAssignable });
    EXPECT_EQ(codes("Dim err As Integer"), Codes { ErrorCode::SyntaxError });
}

TEST_F(ScriptErrorHandlerTests, WhatSetsErr) {
    const auto after = [&](const std::string& statement) { return run("Dim s As String\nDim n As Integer\nDim list(2) As Integer\nOpen \"new.txt\" For Output As #1\nErr = 9\n" + statement + "\nn = Err\nPrint #1, \"\"\nClose\nPrint \"|\"; n"); };
    EXPECT_EQ(after("Print 1;"), " 1| 0\n");
    EXPECT_EQ(after("Print #1, 1"), "| 0\n");
    EXPECT_EQ(after("ReDim list(3)"), "| 0\n");
    EXPECT_EQ(after("Erase list"), "| 0\n");
    EXPECT_EQ(after("n = Lof(1)"), "| 0\n");
    EXPECT_EQ(after("n = Lof(5)"), "| 9\n");
    EXPECT_EQ(after("n = Eof(1)"), "| 9\n");
    EXPECT_EQ(after("n = FileLen(\"missing.txt\")"), "| 1\n");
    EXPECT_EQ(after("n = Kill(\"missing.txt\")"), "| 2\n");
    EXPECT_EQ(after("n = Open(\"missing.txt\" For Input As #2)"), "| 2\n");
    EXPECT_EQ(after("n = MkDir(\"a/b/c\")"), "| 9\n");
    EXPECT_EQ(after("s = Left(\"abc\", 2)"), "| 9\n");
    EXPECT_EQ(after("list(1) = Len(CurDir()) + FileExists(\"a\")"), "| 9\n");
}

TEST_F(ScriptErrorHandlerTests, WithoutAHandler) {
    EXPECT_EQ(run("Error 2"), "error 1: Error 2 (file not found)\n");
    EXPECT_EQ(run("Error(300)"), "error 1: Error 300\n");
    EXPECT_EQ(run("Error -5.6"), "error 1: Error -6\n");
    EXPECT_EQ(codes("Error \"text\""), Codes { ErrorCode::TypeMismatch });
}

// ---------------------------------------------------------------------------
// Syntax
// ---------------------------------------------------------------------------

TEST_F(ScriptErrorHandlerTests, WrongSyntax) {
    EXPECT_EQ(check("On Error Resume Next"), "1,10: Like FreeBASIC, scripts have no 'On Error Resume Next'. Use the result, as in 'If Open(...) <> 0 Then'\n");
    EXPECT_EQ(check("On 1 Goto a, b"), "1,1: Scripts have only 'On Error Goto'. Use 'Select Case' to choose by a number\n");
    EXPECT_EQ(check("a:\nResume"), "2,1: Scripts don't support 'Resume': leave the error handler with Goto\n");
    EXPECT_EQ(check("On Local Error Goto a\na:"), "1,1: 'On Local Error' is outside of a procedure, leave out 'Local'\n");
    EXPECT_EQ(check("On Error Goto missing"), "1,15: Unknown label 'missing'\n");
    EXPECT_EQ(check("Sub A\nOn Error Goto done\nEnd Sub\nA\ndone:"), "2,15: The label 'done' is in another procedure. A jump has to stay in its own\n");
    EXPECT_EQ(codes("On Error Goto 1"), Codes { ErrorCode::Unsupported });
    EXPECT_EQ(codes("On Error Gosub a\na:"), Codes { ErrorCode::Unsupported });
    EXPECT_EQ(codes("On Error Goto (a)\na:"), Codes { ErrorCode::SyntaxError });
    EXPECT_EQ(codes("On Error"), Codes { ErrorCode::SyntaxError });
}

TEST_F(ScriptErrorHandlerTests, SavedScript) {
    const std::string source = "On Error Goto failed\nWork\nPrint 1 \\ (Err - Err)\nEnd\nfailed:\nVar number = Err\nPrint \"main\"; number; Erl\nEnd\n"
                               "Sub Work\nOn Local Error Goto failed\nDim n As Integer\nagain:\nn += 1\nError n\nfailed:\nIf n < 3 Goto again\nPrint \"work\"; n\nEnd Sub";
    const auto environment = makeEnvironment();
    const auto script = Script::compile({ .text = source, .origin = "test" }, environment);
    ASSERT_TRUE(script);
    const auto loaded = Script::load(script->save(), { .text = source, .origin = "test" }, environment);
    ASSERT_TRUE(loaded);
    std::string text;
    std::ignore = loaded->run({ .print = [&](const std::string_view part) { text += part; } });
    EXPECT_EQ(text, "work 3\nmain 11 3\n");
    EXPECT_EQ(run(source), text);
}

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ScriptTestSupport.hpp"
#include "script/ScriptCommand.hpp"

using namespace fbide;
using namespace fbide::script::test;

TEST(ScriptCommandTests, DescribesErrors) {
    const script::Diagnostic diagnostic { .code = script::ErrorCode::TypeMismatch, .position = { .line = 2, .column = 7 }, .message = "Wrong" };
    EXPECT_EQ(ScriptCommand::describe("a.txt", diagnostic), "a.txt(2,7): error: Wrong");
}

TEST(ScriptCommandTests, DescribesActiveProcedures) {
    const auto failed = runScript("Pack 0\nSub Pack(n As Integer)\nPrint 1 \\ n\nEnd Sub");
    ASSERT_TRUE(failed.result.error);
    EXPECT_EQ(ScriptCommand::describe("a.txt", *failed.result.error), "a.txt(3,7): error: Integer division by zero\n    in Pack, line 3\n    in the main program, line 1");

    const auto main = runScript("Print 1 \\ Len(\"\")");
    ASSERT_TRUE(main.result.error);
    EXPECT_EQ(ScriptCommand::describe("a.txt", *main.result.error), "a.txt(1,7): error: Integer division by zero");

    const auto endless = runScript("Sub A\nA\nEnd Sub\nA");
    ASSERT_TRUE(endless.result.error);
    const auto text = ScriptCommand::describe("a.txt", *endless.result.error);
    EXPECT_EQ(std::ranges::count(text, '\n'), 22);
    EXPECT_TRUE(text.ends_with(" more\n    in the main program, line 4")) << text;
}

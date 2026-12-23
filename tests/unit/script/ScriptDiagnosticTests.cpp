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

auto compile(const std::string_view source, const std::string& origin) -> std::expected<Script, std::vector<Diagnostic>> {
    return Script::compile({ .text = source, .origin = origin }, makeEnvironment());
}

auto errorOf(const std::string_view source, const std::string& origin = "test") -> Diagnostic {
    const auto script = compile(source, origin);
    return script ? script->run({}).error.value() : script.error().front();
}

} // namespace

// ---------------------------------------------------------------------------
// Errors
// ---------------------------------------------------------------------------

TEST(ScriptDiagnosticTests, ErrorsKnowWhereTheScriptIsFrom) {
    const auto wrong = compile("Print 1 +\nPrint missing", "Game: before compile");
    ASSERT_FALSE(wrong);
    ASSERT_EQ(wrong.error().size(), 2U);
    for (const auto& error : wrong.error()) {
        EXPECT_EQ(error.origin, "Game: before compile");
        EXPECT_TRUE(error.calls.empty());
    }
    EXPECT_EQ(wrong.error()[1].position.line, 2);

    const auto stopped = errorOf("Dim a(2) As Integer\nPrint a(5)", "Game: after compile");
    EXPECT_EQ(stopped.origin, "Game: after compile");
    EXPECT_EQ(stopped.code, ErrorCode::IndexOutOfBounds);
    EXPECT_EQ(stopped.position, (Position { .line = 2, .column = 7 }));
    ASSERT_EQ(stopped.calls.size(), 1U);
}

/// A cached script can be used at another place.
TEST(ScriptDiagnosticTests, LoadedScriptsHaveTheirNewOrigin) {
    constexpr std::string_view source = "Fail \"no\"";
    const auto original = compile(source, "a.txt");
    ASSERT_TRUE(original);
    const auto loaded = Script::load(original->save(), { .text = source, .origin = "b.txt" }, makeEnvironment());
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded->run({}).error.value().origin, "b.txt");
    EXPECT_EQ(original->run({}).error.value().origin, "a.txt");
}

TEST(ScriptDiagnosticTests, MessagesAreAlwaysReadable) {
    EXPECT_EQ(errorOf("Fail \"a\" & Chr(255) & \"b\"").message, "a\uFFFDb");
    EXPECT_EQ(errorOf("Fail \"one\" & Chr(10) & \"two\"").message, "one\ntwo");

#ifdef _WIN32
    EXPECT_EQ(errorOf("Print FileExists(\"a\" & Chr(200))").message, "'a\uFFFD' isn't valid UTF-8");
#endif

    EXPECT_EQ(toValidUtf8(""), "");
    EXPECT_EQ(toValidUtf8("a \u00E4 \u20AC \U0001F600"), "a \u00E4 \u20AC \U0001F600");
    EXPECT_EQ(toValidUtf8("\xFF"), "\uFFFD");
    EXPECT_EQ(toValidUtf8("\xE2\x82"), "\uFFFD\uFFFD"); // Cut off.
    EXPECT_EQ(toValidUtf8("\xC3"
                          "a\x80"),
        "\uFFFD"
        "a\uFFFD");                                               // Start and rest without each other.
    EXPECT_EQ(toValidUtf8("\xC0\xAF"), "\uFFFD\uFFFD");           // Longer than needed.
    EXPECT_EQ(toValidUtf8("\xED\xA0\x80"), "\uFFFD\uFFFD\uFFFD"); // Half of a character of UTF-16.
    EXPECT_EQ(toValidUtf8("\xF4\x90\x80\x80x").back(), 'x');      // After the last character.
}

// ---------------------------------------------------------------------------
// As text
// ---------------------------------------------------------------------------

TEST(ScriptDiagnosticTests, Text) {
    EXPECT_EQ(toText({ .code = ErrorCode::TypeMismatch, .position = { .line = 2, .column = 7 }, .message = "Wrong", .origin = "a.txt" }), "a.txt(2,7): error: Wrong");
    EXPECT_EQ(toText(errorOf("Print 1 \\ Len(\"\")", "a.txt")), "a.txt(1,7): error: Integer division by zero");
}

TEST(ScriptDiagnosticTests, TextWithActiveProcedures) {
    EXPECT_EQ(toText(errorOf("Pack 0\nSub Pack(n As Integer)\nPrint 1 \\ n\nEnd Sub", "a.txt")), "a.txt(3,7): error: Integer division by zero\n    in Pack, line 3\n    in the main program, line 1");

    const auto endless = toText(errorOf("Sub A\nA\nEnd Sub\nA"));
    EXPECT_EQ(std::ranges::count(endless, '\n'), 22);
    EXPECT_TRUE(endless.ends_with(" more\n    in the main program, line 4")) << endless;
}

// ---------------------------------------------------------------------------
// One mistake, one error
// ---------------------------------------------------------------------------

TEST(ScriptDiagnosticTests, StartOfABlockWithAnError) {
    EXPECT_EQ(check("If 1 = 1\nPrint 1\nElse\nPrint 2\nEnd If"), "1,9: Expected 'Then'\n");
    EXPECT_EQ(check("Fo i As Integer = 1 To 3\nPrint i\nNext"), "1,6: Expected the end of the statement, found 'As'\n");
    EXPECT_EQ(check("Su Pack(file As String)\nPrint file\nEnd Sub"), "1,14: Expected ')', found 'As'\n");
}

TEST(ScriptDiagnosticTests, EndOfABlockWithAnError) {
    EXPECT_EQ(check("Do\nPrint 1\nWend"), "3,1: 'Wend' without the start of its block\n");
    EXPECT_EQ(check("Type T\nx As Integer\nEn Type\nDim a As T\nFor i As Integer = 1 To 2\na.x += i\nNext\nPrint a.x"), "3,1: Expected a field or 'End Type', found 'En'\n");
    EXPECT_EQ(check("Type T\nx As Integer\nSub A\nPrint 1\nEnd Sub\nA"), "3,1: Missing 'End Type' for the 'Type' in line 1\n");
    // These have nothing to do with each other.
    EXPECT_EQ(check("Next\nEnd If"), "1,1: 'Next' without the start of its block\n2,1: 'End If' without the start of its block\n");
    EXPECT_EQ(check("Print 1 +\nFor i As Integer = 1 To 3\nPrint i"), "1,10: Expected a value\n3,8: Missing 'Next' for the 'For' in line 2\n");
}

TEST(ScriptDiagnosticTests, ProcedureWithoutItsParameters) {
    EXPECT_EQ(check("Pack \"a\", 2\nSub Pack(file As, count As Integer)\nPrint file; count\nEnd Sub"), "2,17: Expected a type\n");
    // Its body is still checked.
    EXPECT_EQ(check("Sub Pack(file As, count As Integer)\nPrint missing\nEnd Sub"), "1,17: Expected a type\n2,7: Unknown name 'missing'\n");
}

TEST(ScriptDiagnosticTests, HalfOfACallIsNotChecked) {
    EXPECT_EQ(check("FileCopy \"a\" \"b\""), "1,14: Expected the end of the statement\n");
    EXPECT_EQ(check("Dim len As Integer 5\nlen = 1\nPrint len"), "1,20: Expected the end of the statement\n");
    EXPECT_EQ(check("If 1 Then FileCopy \"a\" \"b\"\nPrint missing"), "1,24: Expected the end of the statement\n2,7: Unknown name 'missing'\n");
}

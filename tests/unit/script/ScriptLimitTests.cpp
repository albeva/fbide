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
using namespace std::chrono_literals;

namespace {

constexpr std::size_t kMegabyte = 1024 * 1024;

auto runFor(const std::string_view source, const std::chrono::milliseconds limit) -> Outcome {
    return runScript(source, makeEnvironment(), { .timeLimit = limit });
}

auto runWithin(const std::string_view source, const std::size_t memory) -> Outcome {
    return runScript(source, makeEnvironment(), { .memoryLimit = memory });
}

auto codeOf(const Outcome& outcome) -> std::optional<ErrorCode> {
    return outcome.result.error ? std::optional { outcome.result.error->code } : std::nullopt;
}

} // namespace

TEST(ScriptLimitTests, Time) {
    const auto start = std::chrono::steady_clock::now();
    const auto outcome = runFor("Print 1\nDo : Loop", 50ms);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    EXPECT_EQ(codeOf(outcome), ErrorCode::TimeLimit) << outcome.output;
    EXPECT_EQ(outcome.result.error->position.line, 2);
    EXPECT_FALSE(outcome.result.isCancelled);
    EXPECT_GE(elapsed, 50ms);
    EXPECT_LT(elapsed, 5s);
}

TEST(ScriptLimitTests, HandlersDoNotGetIt) {
    EXPECT_EQ(codeOf(runFor("On Error Goto Failed\nDo : Loop\nFailed: Print 1", 30ms)), ErrorCode::TimeLimit);
    EXPECT_EQ(codeOf(runFor("On Error Goto Again\nAgain:\nDim n As Integer\nPrint 1 \\ n\n", 30ms)), ErrorCode::TimeLimit);
    EXPECT_EQ(codeOf(runWithin("On Error Goto Failed\nDim s As String = \"x\"\nDo : s &= s : Loop\nFailed: Print 1", 4 * kMegabyte)), ErrorCode::MemoryLimit);
}

TEST(ScriptLimitTests, FunctionsOfTheHost) {
    // `Sleep` looks at `isCancelled`.
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(codeOf(runFor("Sleep 60000", 50ms)), ErrorCode::TimeLimit);
    EXPECT_LT(std::chrono::steady_clock::now() - start, 5s);
}

TEST(ScriptLimitTests, EnoughTimeAndMemory) {
    const auto outcome = runScript("Dim n As Integer\nFor i As Integer = 1 To 1000 : n += i : Next\nPrint n", makeEnvironment(), { .timeLimit = 1min, .memoryLimit = kMegabyte });
    EXPECT_EQ(outcome.output, " 500500\n");
}

TEST(ScriptLimitTests, TimeOfEachCall) {
    std::optional<ScriptProcedure<void(std::int64_t)>> wait;
    const auto environment = makeEnvironment([&](Environment& env) { wait = env.procedure<void(std::int64_t)>("Wait", { "time" }); });
    const auto script = Script::compile({ .text = "Sub Wait(time As Integer)\nIf time < 0 Then\nDo : Loop\nEnd If\nSleep time\nEnd Sub", .origin = "test" }, environment);
    ASSERT_TRUE(script.has_value());
    auto instance = script->start({ .timeLimit = 400ms });
    ASSERT_FALSE(instance.run().error);
    // Together these are longer than the limit.
    for (int count = 0; count < 5; count++) {
        EXPECT_TRUE((*wait)(instance, 120).has_value());
    }
    const auto late = (*wait)(instance, -1);
    ASSERT_FALSE(late.has_value());
    EXPECT_EQ(late.error().error->code, ErrorCode::TimeLimit);
    EXPECT_TRUE((*wait)(instance, 0).has_value()); // It can be called again.
}

TEST(ScriptLimitTests, GrowingValues) {
    for (const auto* const source : {
             "Dim s As String = \"x\"\nDo : s &= s : Loop",
             "Dim s As String = \"x\"\nDo : s = s & s & \"y\" : Loop",
             "Dim a() As Integer\nDo : ArrayAdd(a(), 1) : Loop",
             "Dim a() As Integer\nDim n As Integer\nDo : n += 1000 : ReDim Preserve a(n) : Loop",
             "Dim a() As Integer\nReDim a(10000000)",
             "Dim d(String) As Integer, i As Integer\nDo : i += 1 : d(Str(i)) = i : Loop",
             "Dim s As String = Space(20000000)",
             "Dim s As String = String(20000000, \"x\")",
             "Type T\ns As String\nEnd Type\nDim a() As T, t As T\nDo : t.s = Space(1000) : ArrayAdd(a(), t) : Loop",
             "Sub S(n As Integer)\nDim a(1000) As Integer\nS n + 1\nEnd Sub\nS 1",
             "Dim s As String = Space(100000)\nDo : s = Replace(s, \" \", \"  \") : Loop",
             "Dim s As String = Space(100000)\ns = Replace(s, \" \", s)", // Ten billion characters.
         }) {
        const auto outcome = runWithin(source, 8 * kMegabyte);
        EXPECT_EQ(codeOf(outcome), ErrorCode::MemoryLimit) << source << "\n"
                                                           << outcome.output.substr(0, 200);
    }
}

TEST(ScriptLimitTests, MemoryThatIsFreeAgain) {
    // Uses hundreds of megabytes in total, but not at the same time.
    const auto outcome = runWithin("For i As Integer = 1 To 300\nDim s As String = Space(1000000)\nDim a(10000) As Integer\nNext\nDim t As String\nFor i As Integer = 1 To 300\nt = Space(1000000 + i)\nNext\nPrint Len(t)", 8 * kMegabyte);
    EXPECT_EQ(outcome.output, " 1000300\n");
}

TEST(ScriptLimitTests, MessagesNameTheLimit) {
    EXPECT_EQ(runWithin("Dim s As String = Space(20000000)", 8 * kMegabyte).output, "error 1: The script used more than 8 MB of memory\n");
    EXPECT_EQ(runFor("Do : Loop", 20ms).output, "error 1: The script took more than 20 ms\n");
}

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <future>
#include <thread>
#include "ScriptFolderTest.hpp"

using namespace fbide::script;
using namespace fbide::script::test;

namespace {

/// Procedures that the host calls in these tests.
struct Hooks {
    std::optional<ScriptProcedure<void(const std::string&)>> onSave;
    std::optional<ScriptProcedure<bool()>> canClose;
    std::optional<ScriptProcedure<double(std::int64_t, double)>> calculate;
    std::optional<ScriptProcedure<void(std::vector<std::string>&, std::string&)>> change;
};

struct Loaded {
    std::string output;
    Hooks hooks;
    std::optional<Instance> instance;
    RunResult result; ///< Of the main program.
    std::string errors;
};

/// Starts a script and runs its main program.
auto load(const std::string_view source, RunOptions options = {}, const std::function<void(Environment&)>& extend = {}) -> std::unique_ptr<Loaded> {
    auto loaded = std::make_unique<Loaded>();
    auto& hooks = loaded->hooks;
    const auto environment = makeEnvironment([&](Environment& env) {
        hooks.onSave = env.procedure<void(const std::string&)>("OnSave", { "path" });
        hooks.canClose = env.procedure<bool()>("CanClose", {});
        hooks.calculate = env.procedure<double(std::int64_t, double)>("Calculate", { "count", "factor" });
        hooks.change = env.procedure<void(std::vector<std::string>&, std::string&)>("Change", { "list", "text" });
        if (extend) {
            extend(env);
        }
    });
    const auto script = Script::compile({ .text = source, .origin = "test" }, environment);
    if (!script) {
        loaded->errors = describeErrors(script.error());
        return loaded;
    }
    options.print = [&output = loaded->output](const std::string_view text) { output += text; };
    loaded->instance = script->start(options);
    loaded->result = loaded->instance->run();
    return loaded;
}

auto describe(const RunResult& result) -> std::string {
    return result.error ? describeErrors({ *result.error }) : "exit " + std::to_string(result.exitCode);
}

constexpr auto kInvalid = "Dim Shared n As Integer\nSub OnSave(path As String)\nn += 1 : Print path; n\nEnd Sub\n";

} // namespace

TEST(ScriptInstanceTests, VariablesStay) {
    const auto loaded = load("Dim Shared n As Integer\nDim Shared paths() As String\nSub OnSave(path As String)\nn += 1 : ArrayAdd(paths(), path) : Print path; n; ArrayLen(paths())\nEnd Sub\nPrint \"start\"");
    ASSERT_TRUE(loaded->instance && loaded->instance->isLoaded());
    ASSERT_TRUE(loaded->hooks.onSave->isIn(*loaded->instance));
    EXPECT_TRUE((*loaded->hooks.onSave)(*loaded->instance, "a.bas").has_value());
    EXPECT_TRUE((*loaded->hooks.onSave)(*loaded->instance, "b.bas").has_value());
    EXPECT_EQ(loaded->output, "start\na.bas 1 1\nb.bas 2 2\n");
    EXPECT_EQ(describe(loaded->instance->finish()), "exit 0");
    EXPECT_FALSE(loaded->instance->isLoaded());
}

TEST(ScriptInstanceTests, Results) {
    const auto loaded = load("Function CanClose() As Boolean\nReturn False\nEnd Function\nFunction Calculate(count As Integer, factor As Double) As Double\ncount += 1\nReturn count * factor\nEnd Function");
    ASSERT_TRUE(loaded->instance);
    const auto canClose = (*loaded->hooks.canClose)(*loaded->instance);
    ASSERT_TRUE(canClose.has_value());
    EXPECT_FALSE(*canClose);
    const auto number = (*loaded->hooks.calculate)(*loaded->instance, 3, 0.5);
    ASSERT_TRUE(number.has_value());
    EXPECT_EQ(*number, 2);
}

TEST(ScriptInstanceTests, ArgumentsByReference) {
    const auto loaded = load("Sub Change(list() As String, ByRef text As String)\nArrayAdd(list(), text) : text = \"new\"\nEnd Sub");
    ASSERT_TRUE(loaded->instance);
    std::vector<std::string> list { "a" };
    std::string text = "b";
    ASSERT_TRUE((*loaded->hooks.change)(*loaded->instance, list, text).has_value());
    EXPECT_EQ(list, (std::vector<std::string> { "a", "b" }));
    EXPECT_EQ(text, "new");
}

TEST(ScriptInstanceTests, ErrorInACall) {
    const auto loaded = load("Dim Shared n As Integer\nSub OnSave(path As String)\nn += 1\nInner n\nPrint path\nEnd Sub\nSub Inner(k As Integer)\nIf k = 1 Then Print 1 \\ (k - 1)\nEnd Sub");
    ASSERT_TRUE(loaded->instance);
    const auto failed = (*loaded->hooks.onSave)(*loaded->instance, "a");
    ASSERT_FALSE(failed.has_value());
    EXPECT_EQ(describe(failed.error()), "8,21: Integer division by zero\n");
    ASSERT_EQ(failed.error().error->calls.size(), 2);
    EXPECT_EQ(failed.error().error->calls[0].procedure, "Inner");
    EXPECT_EQ(failed.error().error->calls[1].procedure, "OnSave");
    EXPECT_EQ(failed.error().error->origin, "test");
    // It can be called again.
    EXPECT_TRUE(loaded->instance->isLoaded());
    EXPECT_TRUE((*loaded->hooks.onSave)(*loaded->instance, "b").has_value());
    EXPECT_EQ(loaded->output, "b\n");
}

TEST(ScriptInstanceTests, HandlersInACall) {
    // The handler of the main program is no longer there, as its lines are done.
    const auto loaded = load("On Error Goto Failed\nPrint \"main\"\nGoto Done\nFailed:\nPrint \"handler\"\nDone:\nSub OnSave(path As String)\nOn Local Error Goto Failed\nPrint MonthName(13)\nExit Sub\nFailed:\nDim n As Integer = Err : Print \"local\"; n\nEnd Sub\nFunction CanClose() As Boolean\nPrint MonthName(14)\nReturn True\nEnd Function");
    ASSERT_TRUE(loaded->instance) << loaded->errors;
    EXPECT_TRUE((*loaded->hooks.onSave)(*loaded->instance, "a").has_value());
    const auto failed = (*loaded->hooks.canClose)(*loaded->instance);
    ASSERT_FALSE(failed.has_value());
    EXPECT_EQ(describe(failed.error()), "15,7: There is no month 14\n");
    EXPECT_EQ(loaded->output, "main\nlocal 1\n");
}

TEST(ScriptInstanceTests, CallDuringACall) {
    Loaded* self = nullptr;
    const auto loaded = load("Sub OnSave(path As String)\nCallHost()\nEnd Sub", {}, [&](Environment& env) {
        env.function("CallHost", {}, [&]() -> std::expected<void, std::string> {
            EXPECT_THROW((void)(*self->hooks.onSave)(*self->instance, "again"), std::invalid_argument);
            EXPECT_THROW(self->instance->finish(), std::invalid_argument);
            return {};
        });
    });
    ASSERT_TRUE(loaded->instance) << loaded->errors;
    self = loaded.get();
    EXPECT_TRUE((*loaded->hooks.onSave)(*loaded->instance, "a").has_value());
    EXPECT_TRUE((*loaded->hooks.onSave)(*loaded->instance, "b").has_value());
}

TEST(ScriptInstanceTests, UseByTwoThreads) {
    std::promise<void> hasStarted;
    std::promise<void> canEnd;
    const auto environment = makeEnvironment([&](Environment& env) {
        env.function("Meet", {}, [&] {
            hasStarted.set_value();
            canEnd.get_future().wait();
        });
    });
    const auto script = Script::compile({ .text = "Meet : Print 1", .origin = "test" }, environment);
    ASSERT_TRUE(script.has_value());
    auto instance = script->start({});
    std::thread runner { [&] { EXPECT_EQ(describe(instance.run()), "exit 0"); } };
    hasStarted.get_future().wait();
    EXPECT_THROW((void)instance.run(), std::invalid_argument);
    EXPECT_THROW((void)instance.finish(), std::invalid_argument);
    canEnd.set_value();
    runner.join();
    EXPECT_EQ(describe(instance.finish()), "exit 0");
}

TEST(ScriptInstanceTests, ManyScriptsAtTheSameTime) {
    constexpr std::string_view source = "Type T\nname As String\nvalues(3) As Double\nEnd Type\nDim Shared count As Integer\n"
                                        "Function Text(ByRef t As T) As String\ncount += 1\nt.values(count Mod 4) += 0.5\nReturn t.name & t.values(count Mod 4)\nEnd Function\n"
                                        "Dim list(9) As T, d(String) As String, s As String\n"
                                        "For i As Integer = 0 To 999\nlist(i Mod 10).name = \"n\" & i\nd(\"k\" & (i Mod 7)) = Text(list(i Mod 10))\nNext\n"
                                        "For i As Integer = 0 To 6 : s &= d(\"k\" & i) & \" \" : Next\nPrint s; count";
    const auto environment = makeEnvironment();
    const auto script = Script::compile({ .text = source, .origin = "test" }, environment);
    ASSERT_TRUE(script.has_value());
    const auto runOnce = [&] {
        std::string output;
        EXPECT_FALSE(script->run({ .print = [&](const std::string_view text) { output += text; } }).error);
        return output;
    };
    const auto expected = runOnce();
    EXPECT_TRUE(expected.ends_with(" 1000\n")) << expected;
    std::vector<std::thread> threads;
    for (int number = 0; number < 8; number++) {
        threads.emplace_back([&] {
            for (int round = 0; round < 20; round++) {
                EXPECT_EQ(runOnce(), expected);
            }
        });
    }
    std::ranges::for_each(threads, &std::thread::join);
}

TEST(ScriptInstanceTests, EndOfAScript) {
    auto loaded = load("Sub OnSave(path As String)\nEnd 3\nEnd Sub");
    ASSERT_TRUE(loaded->instance);
    const auto ended = (*loaded->hooks.onSave)(*loaded->instance, "a");
    ASSERT_FALSE(ended.has_value());
    EXPECT_EQ(describe(ended.error()), "exit 3");
    EXPECT_FALSE(loaded->instance->isLoaded());
    EXPECT_THROW((void)(*loaded->hooks.onSave)(*loaded->instance, "b"), std::invalid_argument);
    EXPECT_EQ(describe(loaded->instance->finish()), "exit 0");

    loaded = load("Dim n As Integer : Print 1 \\ n\nSub OnSave(path As String)\nEnd Sub");
    EXPECT_EQ(describe(loaded->result), "1,26: Integer division by zero\n");
    EXPECT_FALSE(loaded->instance && loaded->instance->isLoaded());

    loaded = load("End 4\nSub OnSave(path As String)\nEnd Sub");
    EXPECT_EQ(describe(loaded->result), "exit 4");
    EXPECT_FALSE(loaded->instance->isLoaded());
}

TEST(ScriptInstanceTests, WrongUse) {
    const auto environment = makeEnvironment([](Environment& env) { (void)env.procedure<void(const std::string&)>("OnSave", { "path" }); });
    const auto script = Script::compile({ .text = kInvalid, .origin = "test" }, environment);
    ASSERT_TRUE(script.has_value());
    auto instance = script->start({});
    std::vector<Value> arguments { std::string { "a" } };
    EXPECT_THROW((void)instance.call("OnSave", arguments), std::invalid_argument); // Before the main program.
    EXPECT_EQ(describe(instance.run()), "exit 0");
    EXPECT_THROW((void)instance.run(), std::invalid_argument);
    EXPECT_TRUE(instance.call("onsave", arguments).has_value());
    EXPECT_THROW((void)instance.call("Other", arguments), std::invalid_argument);
    EXPECT_THROW((void)instance.call("OnSave", {}), std::invalid_argument);
    std::vector<Value> wrong { 5 };
    EXPECT_THROW((void)instance.call("OnSave", wrong), std::invalid_argument);
    // Another place for the script, also while it is loaded.
    auto moved = std::move(instance);
    EXPECT_TRUE(moved.call("OnSave", arguments).has_value());
}

TEST(ScriptInstanceTests, MissingProcedure) {
    const auto loaded = load("Print 1");
    ASSERT_TRUE(loaded->instance);
    EXPECT_FALSE(loaded->hooks.onSave->isIn(*loaded->instance));
    EXPECT_FALSE(loaded->instance->has("Unknown"));
}

TEST(ScriptInstanceTests, WrongSignature) {
    const auto errorsOf = [](const std::string_view source) { return load(source)->errors; };
    EXPECT_EQ(errorsOf("Print 1\nSub OnSave(count As Integer)\nEnd Sub"), "2,1: The host calls 'OnSave', so it has to be 'Sub OnSave(path As String)'\n");
    EXPECT_EQ(errorsOf("Function OnSave(path As String) As Integer\nReturn 1\nEnd Function"), "1,1: The host calls 'OnSave', so it has to be 'Sub OnSave(path As String)'\n");
    EXPECT_EQ(errorsOf("Function CanClose() As Integer\nReturn 1\nEnd Function"), "1,1: The host calls 'CanClose', so it has to be 'Function CanClose() As Boolean'\n");
    EXPECT_EQ(errorsOf("Sub Change(list() As Integer, ByRef text As String)\nEnd Sub"), "1,1: The host calls 'Change', so it has to be 'Sub Change(list() As String, ByRef text As String)'\n");
    EXPECT_EQ(errorsOf("Sub Change(list() As String, ByVal text As String)\nEnd Sub"), "1,1: The host calls 'Change', so it has to be 'Sub Change(list() As String, ByRef text As String)'\n");
    EXPECT_EQ(errorsOf("Sub Change(list() As String, text As String)\nEnd Sub"), ""); // Texts are passed by reference.
    EXPECT_EQ(errorsOf("Sub OnSave(ByRef path As String)\npath = \"\"\nEnd Sub"), "");
    EXPECT_EQ(errorsOf("Sub OnSave(other As String)\nEnd Sub"), ""); // Names can differ.
    EXPECT_EQ(errorsOf("Namespace N\nSub OnSave()\nEnd Sub\nEnd Namespace"), "");
}

TEST(ScriptInstanceTests, SavedScripts) {
    constexpr std::string_view source = "Dim Shared n As Integer = 5\nSub OnSave(path As String)\nPrint path; n\nEnd Sub";
    std::optional<ScriptProcedure<void(const std::string&)>> onSave;
    const auto environment = makeEnvironment([&](Environment& env) { onSave = env.procedure<void(const std::string&)>("OnSave", { "path" }); });
    const auto script = Script::compile({ .text = source, .origin = "test" }, environment);
    ASSERT_TRUE(script.has_value());
    const auto loaded = Script::load(script->save(), { .text = source, .origin = "test" }, environment);
    ASSERT_TRUE(loaded.has_value());
    std::string output;
    auto instance = loaded->start({ .print = [&](const std::string_view text) { output += text; } });
    EXPECT_EQ(describe(instance.run()), "exit 0");
    ASSERT_TRUE(onSave->isIn(instance));
    EXPECT_TRUE((*onSave)(instance, "x").has_value());
    EXPECT_EQ(output, "x 5\n");
}

class ScriptInstanceFileTests : public ScriptFolderTest {
protected:
    /// Contents of a file, with LF on every platform.
    [[nodiscard]] auto readLines(const std::string_view name) const -> std::string {
        auto text = read(name);
        std::erase(text, '\r');
        return text;
    }
};

TEST_F(ScriptInstanceFileTests, FilesStayOpen) {
    const auto loaded = load("Open \"log.txt\" For Output As #1\nSub OnSave(path As String)\nPrint #1, path\nEnd Sub", { .folder = m_folder });
    ASSERT_TRUE(loaded->instance && loaded->instance->isLoaded());
    EXPECT_TRUE((*loaded->hooks.onSave)(*loaded->instance, "a").has_value());
    EXPECT_TRUE((*loaded->hooks.onSave)(*loaded->instance, "b").has_value());
    EXPECT_EQ(describe(loaded->instance->finish()), "exit 0");
    EXPECT_EQ(readLines("log.txt"), "a\nb\n");
}

TEST_F(ScriptInstanceFileTests, FilesAreClosedWithTheScript) {
    {
        const auto loaded = load("Open \"log.txt\" For Output As #1\nPrint #1, \"x\"", { .folder = m_folder });
        ASSERT_TRUE(loaded->instance && loaded->instance->isLoaded());
    }
    EXPECT_EQ(readLines("log.txt"), "x\n");
}

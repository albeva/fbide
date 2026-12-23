//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <stdexcept>
#include "ScriptTestSupport.hpp"

using namespace fbide::script;
using namespace fbide::script::test;

namespace {

/// Signature that a script sees for a function.
auto signatureOf(const Environment& environment, const std::string& name) -> std::string {
    const auto& function = std::get<std::vector<HostFunction>>(*environment.find(name)).back();
    std::string text = "(";
    for (const auto& parameter : function.signature.parameters) {
        text += (text.size() > 1 ? ", " : "") + std::string { parameter.isByRef ? "ByRef " : "" } + parameter.name + " As " + parameter.type.name();
        if (parameter.defaultValue) {
            text += " = " + parameter.defaultValue->toText();
        }
    }
    return text + ") As " + function.signature.result.name();
}

} // namespace

TEST(ScriptEnvironmentTests, DeducesSignatures) {
    Environment env;
    env.function("A", { "a", "b", "c", "d" }, [](bool, std::int64_t, double, const std::string&) {});
    EXPECT_EQ(signatureOf(env, "a"), "(a As Boolean, b As Integer, c As Double, d As String) As nothing");
    env.function("B", { "list", { "text", "x" } }, [](const std::vector<std::string>&, std::string) { return 0.5; });
    EXPECT_EQ(signatureOf(env, "B"), "(list As String(), text As String = x) As Double");
    env.function("C", { "a", "b" }, [](std::int64_t&, std::vector<std::string>&) { return true; });
    EXPECT_EQ(signatureOf(env, "C"), "(ByRef a As Integer, ByRef b As String()) As Boolean");
    env.function("D", { { "a", 1 } }, [](Call&, double) -> Status { return {}; });
    EXPECT_EQ(signatureOf(env, "D"), "(a As Double = 1) As Integer");
    env.function("E", {}, [](Call&) -> std::expected<std::string, std::string> { return "x"; });
    EXPECT_EQ(signatureOf(env, "E"), "() As String");
    env.function("F", {}, []() -> std::expected<void, std::string> { return {}; });
    EXPECT_EQ(signatureOf(env, "F"), "() As nothing");
}

TEST(ScriptEnvironmentTests, CallsFunctions) {
    Environment env;
    env.function("Change", { "text", "list", "count" }, [](std::string& text, std::vector<std::int64_t>& list, const std::int64_t count) {
        text += "!";
        list.push_back(count);
        return static_cast<std::int64_t>(list.size());
    });
    Call call { {}, {}, nullptr };
    std::vector<Value> values { "a", Array { .element = { .base = BaseType::Integer } }, 7 };
    const auto result = std::get<std::vector<HostFunction>>(*env.find("change")).front().invoke(call, values);
    EXPECT_EQ(result.value.as<std::int64_t>(), 1);
    EXPECT_EQ(values[0].as<std::string>(), "a!");
    EXPECT_EQ(values[1].as<Array>().items.at(0).as<std::int64_t>(), 7);
}

TEST(ScriptEnvironmentTests, TextsAreNotCopiedToLookAtThem) {
    const std::string* seen = nullptr;
    Environment env;
    env.function("Look", { "text" }, [&](const std::string& text) { seen = &text; });
    Call call { {}, {}, nullptr };
    const Value original { "text" };
    std::vector values { original };
    std::ignore = std::get<std::vector<HostFunction>>(*env.find("look")).front().invoke(call, values);
    EXPECT_EQ(seen, &original.as<std::string>());
}

TEST(ScriptEnvironmentTests, RefusesWrongUse) {
    Environment env;
    env.constant("Taken", 1);
    env.function("Twice", { "a" }, [](std::int64_t) {});
    const auto nothing = [] {};
    EXPECT_THROW(env.constant("taken", 2), std::invalid_argument);
    EXPECT_THROW(env.function("Taken", {}, nothing), std::invalid_argument);
    EXPECT_THROW(env.constant("Twice", 2), std::invalid_argument);
    EXPECT_THROW(env.function("Twice", { "b" }, [](std::int64_t) {}), std::invalid_argument);
    EXPECT_THROW(env.constant("", 1), std::invalid_argument);
    EXPECT_THROW(env.constant("1a", 1), std::invalid_argument);
    EXPECT_THROW(env.constant("a b", 1), std::invalid_argument);
    for (const auto* name : { "a.", ".a", "a..b", "a.b.", "a.1", "a.b c.d", "." }) {
        EXPECT_THROW(env.constant(name, 1), std::invalid_argument) << name;
    }
    EXPECT_THROW(env.constant("Next", 1), std::invalid_argument);
    EXPECT_THROW(env.constant("For.a", 1), std::invalid_argument);
    EXPECT_THROW(env.function("Names", {}, [](std::int64_t) {}), std::invalid_argument);
    EXPECT_THROW(env.function("Defaults", { { "a", 1 }, "b" }, [](std::int64_t, std::int64_t) {}), std::invalid_argument);
    EXPECT_THROW(env.function("Types", { { "a", "x" } }, [](std::int64_t) {}), std::invalid_argument);
    // A name is a namespace or something else.
    EXPECT_NO_THROW(env.constant("Space.Next.Name", 1));
    EXPECT_THROW(env.constant("Space", 1), std::invalid_argument);
    EXPECT_THROW(env.constant("space.next", 1), std::invalid_argument);
    EXPECT_THROW(env.function("Space.Next", {}, nothing), std::invalid_argument);
    EXPECT_THROW(env.constant("Taken.Name", 1), std::invalid_argument);
    EXPECT_THROW(env.constant("Space.Next.Name.Inner", 1), std::invalid_argument);
    EXPECT_NO_THROW(env.function("Twice", { "a" }, [](const std::string&) {}));
}

TEST(ScriptEnvironmentTests, LibraryIsValid) {
    EXPECT_NO_THROW(std::ignore = makeEnvironment());
}

// ---------------------------------------------------------------------------
// Use from scripts
// ---------------------------------------------------------------------------

TEST(ScriptEnvironmentTests, FunctionOfTheHost) {
    std::string received;
    const auto env = makeEnvironment([&](Environment& target) {
        target.function("Greeting", { "who" }, [&](const std::string& who) {
            received = who;
            return "Hi " + who;
        });
    });
    EXPECT_EQ(run("Print Greeting(\"Ann\")", env), "Hi Ann\n");
    EXPECT_EQ(received, "Ann");
    received.clear();
    EXPECT_EQ(check("Print Greeting(\"Bob\")\nPrint Greeting(5)", env), "2,16: Argument 'who' of 'Greeting' has to be String, not Integer\n");
    EXPECT_EQ(received, "");
    EXPECT_EQ(check("Print Greeting()", env), "1,7: 'Greeting' needs 1 argument, found 0\n");
}

TEST(ScriptEnvironmentTests, OnlyWhatTheHostProvides) {
    const auto empty = std::make_shared<const Environment>();
    EXPECT_EQ(check("FileCopy \"a\", \"b\"", empty), "1,1: Unknown name 'FileCopy'\n");
    EXPECT_EQ(run("Dim a(2) As Integer : Print UBound(a) + 1; IIf(True, 1, 2)", empty), " 3 1\n");

    auto core = std::make_shared<Environment>();
    addCoreLibrary(*core);
    EXPECT_EQ(codes("Kill \"a\"", core), std::vector { ErrorCode::UnknownName });
}

TEST(ScriptEnvironmentTests, DefaultValues) {
    std::string defined;
    const auto env = makeEnvironment([&](Environment& target) {
        target.function("Define", { "symbol", { "value", "" } }, [&](const std::string& symbol, const std::string& value) { defined += symbol + "=" + value + ";"; });
    });
    EXPECT_EQ(run("Define \"DEBUG\"\nDefine \"LEVEL\", \"2\"", env), "");
    EXPECT_EQ(defined, "DEBUG=;LEVEL=2;");
}

TEST(ScriptEnvironmentTests, ArraysInBothDirections) {
    const auto env = makeEnvironment([](Environment& target) {
        target.function("GetNames", { "names" }, [](std::vector<std::string>& names) { names = { "a", "b", "c" }; });
        target.function("Sort", { "list" }, [](std::vector<std::int64_t>& list) { std::ranges::sort(list); });
        target.variable("App.Files", [] { return std::vector<std::string> { "x", "y" }; });
    });
    EXPECT_EQ(run("Dim n() As String : GetNames n() : Print n(0); n(1); n(2); UBound(n)", env), "abc 2\n");
    EXPECT_EQ(run("Dim a(...) As Integer = {3, 1, 2} : Sort a() : Print a(0); a(1); a(2)", env), " 1 2 3\n");
    EXPECT_EQ(run("Print UBound(App.Files); App.Files(1) : For i As Integer = 0 To UBound(App.Files) : Print App.Files(i); : Next", env), " 1y\nxy");
}

TEST(ScriptEnvironmentTests, ArgumentsByReference) {
    const auto env = makeEnvironment([](Environment& target) {
        target.function("Increase", { "number" }, [](std::int64_t& number) { number++; });
    });
    EXPECT_EQ(run("Dim n As Integer = 4 : Increase n : Print n", env), " 5\n");
    EXPECT_EQ(run("Dim a(2) As Integer : Increase a(1) : Increase a(1) : Print a(1)", env), " 2\n");
    EXPECT_EQ(run("Increase 5 : Print \"ok\"", env), "ok\n");
    EXPECT_EQ(codes("Dim d As Double : Increase d", env), std::vector { ErrorCode::TypeMismatch });
}

TEST(ScriptEnvironmentTests, Overloads) {
    const auto env = makeEnvironment([](Environment& target) {
        target.function("Kind", { "a" }, [](std::int64_t) -> std::string { return "integer"; });
        target.function("Kind", { "a" }, [](double) -> std::string { return "double"; });
        target.function("Kind", { "a" }, [](const std::string&) -> std::string { return "string"; });
        target.function("Kind", { "a", "b" }, [](std::int64_t, double) -> std::string { return "integer, double"; });
        target.function("Kind", { "a", "b" }, [](double, std::int64_t) -> std::string { return "double, integer"; });
    });
    EXPECT_EQ(run("Print Kind(1) : Print Kind(1.5) : Print Kind(\"\") : Print Kind(True) : Print Kind(1, 1.5)", env), "integer\ndouble\nstring\ninteger\ninteger, double\n");
    EXPECT_EQ(check("Print Kind(1, 1)", env), "1,7: Several forms of 'Kind' fit the arguments (Integer, Integer)\n");
    EXPECT_EQ(check("Print Kind(1, \"\")", env), "1,7: No form of 'Kind' fits the arguments (Integer, String)\n");
    EXPECT_EQ(run("Print InStr(\"hello\", \"l\"); InStr(4, \"hello\", \"l\")"), " 3 4\n");
}

TEST(ScriptEnvironmentTests, ConstantsAndVariables) {
    std::int64_t level = 1;
    std::string output;
    const auto env = makeEnvironment([&](Environment& target) {
        target.constant("App.Version", "0.6.0");
        target.variable("Level", [&] { return level; });
        target.variable("Output", [&] { return output; }, [&](const std::string& value) { output = value; });
        target.function("Raise", {}, [&] { level += 10; });
    });
    EXPECT_EQ(run("Print Level : Raise : Print Level", env), " 1\n 11\n");
    EXPECT_EQ(run("Output = \"a\" : Output &= 5 : Print Output", env), "a5\n");
    EXPECT_EQ(output, "a5");
    EXPECT_EQ(run("Const v = App.Version & \"!\" : Print v", env), "0.6.0!\n");
    EXPECT_EQ(check("Level = 2", env), "1,1: 'Level' can only be read\n");
    EXPECT_EQ(check("App.Version = \"\"", env), "1,1: 'Version' is a constant and can't be changed\n");
    EXPECT_EQ(check("Print Version", env), "1,7: Unknown name 'Version'\n");
    EXPECT_EQ(check("Print App.Nothing", env), "1,11: Unknown name 'Nothing' in 'App'\n");
    EXPECT_EQ(check("Print Apps.Version", env), "1,7: Unknown name 'Apps'\n");
}

TEST(ScriptEnvironmentTests, NamesOfTheScriptWin) {
    const auto env = makeEnvironment([](Environment& target) {
        target.function("Target", { "path" }, [](const std::string& path) { return path; });
        target.constant("Build.Name", "host");
        target.constant("Limit", 1);
    });
    EXPECT_EQ(run("Dim target As String = \"a\" : Print target", env), "a\n");
    EXPECT_EQ(run("Const limit = 5 : Print limit", env), " 5\n");
    EXPECT_EQ(run("Print Target(2) : Function Target(n As Integer) As Integer : Return n * 2 : End Function", env), " 4\n");
    EXPECT_EQ(run("Type T : name As String : End Type\nDim build As T : build.name = \"script\" : Print build.name", env), "script\n");
    EXPECT_EQ(run("If 1 Then\nDim limit As Integer = 7\nPrint limit\nEnd If\nPrint limit", env), " 7\n 1\n");
    // Not visible in a procedure, so the host's name is used there.
    EXPECT_EQ(run("Dim limit As Integer = 9 : Show : Sub Show : Print Limit : End Sub", env), " 1\n");
}

TEST(ScriptEnvironmentTests, FailingFunctions) {
    const auto env = makeEnvironment([](Environment& target) {
        target.function("Find", { "name" }, [](const std::string& name) -> std::expected<std::int64_t, std::string> { return std::unexpected("no such target: " + name); });
        target.function("Broken", {}, [] { throw std::runtime_error("broken"); });
        target.variable("Bad", []() -> bool { throw std::runtime_error("bad"); });
    });
    const auto outcome = runScript("Print 1\nPrint 2; Find(\"x\")", env);
    EXPECT_EQ(outcome.output, " 1\n 2error 2: no such target: x\n");
    EXPECT_EQ(outcome.result.error->diagnostic.code, ErrorCode::HostError);
    EXPECT_EQ(outcome.result.error->diagnostic.position.column, 10);
    EXPECT_EQ(run("Broken", env), "error 1: broken\n");
    EXPECT_EQ(run("Print Bad", env), "error 1: bad\n");
}

TEST(ScriptEnvironmentTests, IgnoredStatus) {
    const auto env = makeEnvironment([](Environment& target) {
        target.function("Work", { "code" }, [](const std::int64_t code) -> Status { return { .code = code, .message = code == 1 ? "no work" : "" }; });
    });
    EXPECT_EQ(run("Work 0 : Print \"done\"", env), "done\n");
    const auto outcome = runScript("Print 1\nWork 1\nPrint 2", env);
    EXPECT_EQ(outcome.output, " 1\nerror 2: no work\n");
    EXPECT_EQ(outcome.result.error->diagnostic.code, ErrorCode::IgnoredFailure);
    EXPECT_EQ(outcome.result.exitCode, 1);
    EXPECT_EQ(run("Work 7", env), "error 1: Work failed with the status 7\n");
    EXPECT_EQ(run("If Work(1) <> 0 Then Print \"skipped\"\nDim s As Integer = Work(1) : Print s", env), "skipped\n 1\n");
}

TEST(ScriptEnvironmentTests, StateOfARun) {
    static int finished = 0;
    struct Counter final : RunState {
        std::int64_t value = 0;
        auto finish(Call& call) -> Status override {
            finished++;
            call.print("finish" + std::to_string(value) + "\n");
            return { .code = value > 2 ? 1 : 0, .message = "too many" };
        }
    };
    const auto env = makeEnvironment([](Environment& target) {
        target.function("Count", {}, [](Call& call) { return ++call.state<Counter>().value; });
    });
    finished = 0;
    EXPECT_EQ(run("Print Count(); Count()", env), " 1 2\nfinish2\n");
    EXPECT_EQ(run("Print Count()", env), " 1\nfinish1\n"); // Each run has its own.
    EXPECT_EQ(run("Count : End 5", env), "finish1\n");
    EXPECT_EQ(finished, 3);
    // Not after an error, and it can be one itself.
    EXPECT_EQ(run("Count : Fail \"stop\"", env), "error 1: stop\n");
    EXPECT_EQ(finished, 3);
    const auto outcome = runScript("Count : Count : Count", env);
    EXPECT_EQ(outcome.result.error->diagnostic.message, "too many");
    EXPECT_EQ(outcome.result.exitCode, 1);
}

TEST(ScriptEnvironmentTests, Statements) {
    auto env = std::make_shared<Environment>();
    env->statement("Close", { "number" }, [](Call& call, const std::int64_t number) { call.print("closed" + std::to_string(number)); });
    EXPECT_EQ(run("Close #1, 2", env), "closed1closed2");
    EXPECT_EQ(env->find("Close"), nullptr); // Only for the statement.
    EXPECT_TRUE(env->names().empty());
    EXPECT_THROW(env->statement("Shut", {}, [] {}), std::invalid_argument);
    EXPECT_THROW(env->statement("Close", { "number" }, [](std::int64_t) {}), std::invalid_argument);
}

TEST(ScriptEnvironmentTests, CallGivesAccessToTheRun) {
    const auto env = makeEnvironment([](Environment& target) {
        target.function("Shout", { "text" }, [](Call& call, const std::string& text) { call.print(text + "!\n"); });
        target.function("Where", {}, [](const Call& call) { return call.resolve("a/../b.txt").filename().string(); });
    });
    EXPECT_EQ(run("Print 1 : Shout \"hey\" : Print Where", env), " 1\nhey!\nb.txt\n");
}

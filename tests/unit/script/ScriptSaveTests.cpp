//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <fstream>
#include "ScriptBytecodeText.hpp"
#include "ScriptTestSupport.hpp"
#include "script/Bytecode.hpp"
#include "script/BytecodeFile.hpp"
#include "script/Bytes.hpp"
#include "script/Checker.hpp"
#include "script/Generator.hpp"
#include "script/Lexer.hpp"
#include "script/Parser.hpp"

namespace fs = std::filesystem;
using namespace fbide::script;
using namespace fbide::script::test;

namespace {

/// Uses everything that a file has a place for, and fails at the end.
constexpr std::string_view kEverything = R"(Type Part
    title As String
    sizes(1 To 2) As Integer
End Type
Type Whole
    parts(Any) As Part
    options(String) As Part
    ratio As Double
End Type

Dim Shared total As Integer
Dim whole As Whole
ReDim whole.parts(1)
Change whole.parts(1).title, -5
whole.parts(1).sizes(2) = 9223372036854775807
whole.ratio = 0.1
Print whole.parts(1).title; whole.parts(1).sizes(2); whole.ratio; total; Half(-7); True; App.Version; App.Level
App.Level = 3
Print Left("text", 2); App.Level; Str(1.5)
Dim sizes(String) As Integer, names() As String
sizes("b") += 5 : sizes("a") = 7 : sizes("c") = 0
Erase sizes("c")
Swap sizes("a"), sizes("b")
whole.options("x").title = "text"
Mid(whole.options("x").title, 1, 1) = "T"
Print ArrayKeys(sizes(), names()); names(0); sizes("a"); whole.options("x").title; Trim("xax", Any "x")
Open "none.txt" For Input As #1

Sub Change(ByRef text As String, count As Integer)
    text = text & "changed"
    total += count
End Sub

Function Half(number As Integer) As Double
    Return number / 2
End Function
)";

/// The library with one constant and one variable.
auto makeHost(const std::string& version = "1.0") -> std::shared_ptr<const Environment> {
    return makeEnvironment([&](Environment& environment) {
        environment.constant("App.Version", version);
        const auto level = std::make_shared<std::int64_t>(2);
        environment.variable("App.Level", [level] { return *level; }, [level](const std::int64_t value) { *level = value; });
    });
}

auto save(const std::string_view source, const std::shared_ptr<const Environment>& environment) -> std::string {
    const auto script = Script::compile({ .text = source, .origin = "test" }, environment);
    EXPECT_TRUE(script.has_value());
    return script ? script->save() : std::string {};
}

/// Output, exit code and error of a run.
auto resultOf(const Script& script) -> std::string {
    std::string text;
    const auto result = script.run({ .print = [&](const std::string_view part) { text += part; } });
    text += "exit " + std::to_string(result.exitCode);
    if (result.error) {
        text += "\n" + describeErrors({ *result.error });
        for (const auto& call : result.error->calls) {
            text += call.procedure + " " + std::to_string(call.position.line) + "\n";
        }
    }
    return text;
}

auto errorOf(const std::string_view bytes, const std::string_view source, const std::shared_ptr<const Environment>& environment) -> std::optional<LoadError> {
    const auto script = Script::load(bytes, { .text = source, .origin = "test" }, environment);
    return script ? std::nullopt : std::optional { script.error() };
}

auto listing(const Bytecode& bytecode) -> std::string {
    std::string text;
    for (const auto& procedure : bytecode.procedures) {
        text += procedure.name + ":" + std::to_string(procedure.values) + "," + std::to_string(procedure.references) + "," + std::to_string(procedure.slots) + "\n" + toText(bytecode, procedure);
    }
    return text;
}

auto readFile(const fs::path& path) -> std::string {
    std::ifstream stream { path, std::ios::binary };
    return { std::istreambuf_iterator<char> { stream }, {} };
}

} // namespace

TEST(ScriptSaveTests, Bytes) {
    ByteWriter writer;
    writer.number(5);
    writer.number(300);
    EXPECT_EQ(writer.bytes(), "\x05\xAC\x02");
    writer.number(std::numeric_limits<std::uint64_t>::max());
    writer.text("a\n");
    for (const Value& value : { Value { true }, Value { -3 }, Value { -0.25 }, Value { "text" } }) {
        writer.value(value);
    }

    ByteReader reader { writer.bytes() };
    EXPECT_EQ(reader.number<std::uint32_t>(), 5U);
    EXPECT_EQ(reader.number<std::size_t>(), 300U);
    EXPECT_EQ(reader.number<std::uint64_t>(), std::numeric_limits<std::uint64_t>::max());
    EXPECT_EQ(reader.text(), "a\n");
    EXPECT_TRUE(reader.value().as<bool>());
    EXPECT_EQ(reader.value().as<std::int64_t>(), -3);
    EXPECT_EQ(reader.value().as<double>(), -0.25);
    EXPECT_EQ(reader.value().as<std::string>(), "text");
    EXPECT_TRUE(reader.remaining().empty());
    EXPECT_THROW(std::ignore = reader.byte(), ByteReader::Damaged);
}

TEST(ScriptSaveTests, WrongBytes) {
    EXPECT_THROW(std::ignore = ByteReader { "\x80" }.number<std::uint64_t>(), ByteReader::Damaged);
    EXPECT_THROW(std::ignore = ByteReader { "\xFF\xFF\xFF\xFF\x1F" }.number<std::uint32_t>(), ByteReader::Damaged); // Too large.
    EXPECT_THROW(std::ignore = ByteReader { "\x80\x80\x80\x80\x80\x01" }.number<std::uint32_t>(), ByteReader::Damaged);
    EXPECT_THROW(std::ignore = ByteReader { "\x05"
                                            "ab" }
                     .text(),
        ByteReader::Damaged);
    EXPECT_THROW(std::ignore = ByteReader { "\x09" }.value(), ByteReader::Damaged);
}

TEST(ScriptSaveTests, LoadedScriptIsTheSame) {
    const auto original = Script::compile({ .text = kEverything, .origin = "test" }, makeHost());
    ASSERT_TRUE(original.has_value());
    const auto bytes = original->save();
    const auto loaded = Script::load(bytes, { .text = kEverything, .origin = "test" }, makeHost());
    ASSERT_TRUE(loaded.has_value());

    const auto expected = resultOf(*original);
    EXPECT_TRUE(expected.starts_with("changed 9223372036854775807 0.1-5-3.5true1.0 2\nte 31.5\n 2a 5Texta\n")) << expected;
    EXPECT_TRUE(expected.contains("none.txt")) << expected;
    EXPECT_EQ(resultOf(*loaded), expected);
    EXPECT_EQ(loaded->save(), bytes);
}

TEST(ScriptSaveTests, SamplesAreTheSame) {
    const auto environment = makeEnvironment();
    int count = 0;
    for (const auto& entry : fs::recursive_directory_iterator { fs::path { FBIDE_TEST_DATA_DIR } / "script" }) {
        if (entry.path().extension() != ".txt") {
            continue;
        }
        const auto source = readFile(entry.path());
        std::vector<Diagnostic> diagnostics;
        auto program = Parser { Lexer { source, diagnostics }.tokenize(), diagnostics }.parse();
        Checker { program, *environment, diagnostics }.check();
        ASSERT_TRUE(diagnostics.empty()) << entry.path().filename();
        const auto bytecode = Generator { program }.generate();
        const auto loaded = loadBytecode(saveBytecode(bytecode, 1, *environment), 1, *environment);
        ASSERT_TRUE(loaded.has_value()) << entry.path().filename();
        EXPECT_EQ(listing(*loaded), listing(bytecode)) << entry.path().filename();
        for (std::size_t index = 0; index < bytecode.procedures.size(); index++) {
            EXPECT_EQ(loaded->procedures[index].positions, bytecode.procedures[index].positions);
        }
        count++;
    }
    EXPECT_GE(count, 9);
}

TEST(ScriptSaveTests, ErrorsHaveTheirPlace) {
    constexpr std::string_view source = "Pack 0\n\nSub Pack(n As Integer)\nPrint 1 \\ n\nEnd Sub";
    const auto loaded = Script::load(save(source, makeEnvironment()), { .text = source, .origin = "test" }, makeEnvironment());
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(resultOf(*loaded), "exit 1\n4,7: Integer division by zero\nPack 4\n 1\n");
}

TEST(ScriptSaveTests, RefusesAnotherSource) {
    const auto bytes = save("Print 1", makeHost());
    EXPECT_EQ(errorOf(bytes, "Print 1", makeHost()), std::nullopt);
    EXPECT_EQ(errorOf(bytes, "Print 2", makeHost()), LoadError::OtherSource);
}

TEST(ScriptSaveTests, RefusesAnotherEnvironment) {
    const auto bytes = save("Print App.Version", makeHost("1.0"));
    EXPECT_EQ(errorOf(bytes, "Print App.Version", makeHost("1.0")), std::nullopt);
    EXPECT_EQ(errorOf(bytes, "Print App.Version", makeHost("1.1")), LoadError::OtherEnvironment);
    EXPECT_EQ(errorOf(bytes, "Print App.Version", makeEnvironment()), LoadError::OtherEnvironment);
}

TEST(ScriptSaveTests, RefusesAnotherVersion) {
    auto bytes = save("Print 1", makeEnvironment());
    bytes[5] = '~'; // The first character of the version.
    EXPECT_EQ(errorOf(bytes, "Print 1", makeEnvironment()), LoadError::OtherVersion);
}

TEST(ScriptSaveTests, RefusesDamagedBytes) {
    const auto environment = makeHost();
    const auto bytes = save(kEverything, environment);
    for (std::size_t index = 0; index < bytes.size(); index++) {
        EXPECT_NE(errorOf(bytes.substr(0, index), kEverything, environment), std::nullopt) << "length " << index;
        for (const auto change : { 0x01, 0x80, 0xFF }) {
            auto damaged = bytes;
            damaged[index] = static_cast<char>(damaged[index] ^ change);
            EXPECT_NE(errorOf(damaged, kEverything, environment), std::nullopt) << "byte " << index;
        }
    }
    EXPECT_EQ(errorOf(bytes + "x", kEverything, environment), LoadError::Damaged);
    EXPECT_EQ(errorOf("", kEverything, environment), LoadError::Damaged);
    EXPECT_EQ(errorOf("Print 1", kEverything, environment), LoadError::Damaged);
}

TEST(ScriptSaveTests, FingerprintOfTheEnvironment) {
    using Change = std::function<void(Environment&)>;
    const auto fingerprintOf = [](const std::vector<Change>& changes) {
        Environment environment;
        for (const auto& change : changes) {
            change(environment);
        }
        return environment.fingerprint();
    };
    const Change constant = [](Environment& env) { env.constant("A", 1); };
    const Change function = [](Environment& env) { env.function("F", { "x" }, [](std::int64_t) {}); };
    EXPECT_EQ(fingerprintOf({ constant, function }), fingerprintOf({ function, constant }));

    // Each of these differs from all others.
    const std::vector<std::vector<Change>> environments {
        {},
        { constant },
        { function },
        { constant, function },
        { [](Environment& env) { env.constant("B", 1); } },
        { [](Environment& env) { env.constant("A", 2); } },
        { [](Environment& env) { env.constant("A", 1.0); } },
        { [](Environment& env) { env.constant("A", "1"); } },
        { [](Environment& env) { env.variable("A", [] { return std::int64_t { 1 }; }); } },
        { [](Environment& env) { env.variable("A", [] { return 1.0; }); } },
        { [](Environment& env) { env.variable("A", [] { return std::int64_t { 1 }; }, [](std::int64_t) {}); } },
        { [](Environment& env) { env.function("F", { "x" }, [](double) {}); } },
        { [](Environment& env) { env.function("F", { "x" }, [](std::int64_t&) {}); } },
        { [](Environment& env) { env.function("F", { "x" }, [](const std::vector<std::int64_t>&) {}); } },
        { [](Environment& env) { env.function("F", { "x" }, [](const std::int64_t x) { return x; }); } },
        { [](Environment& env) { env.function("F", { { "x", 1 } }, [](std::int64_t) {}); } },
        { [](Environment& env) { env.function("F", { { "x", 2 } }, [](std::int64_t) {}); } },
        { function, [](Environment& env) { env.function("F", { "x" }, [](double) {}); } },
        { [](Environment& env) { env.statement("Close", {}, [] {}); } },
        { [](Environment& env) { env.function("F", { "x" }, [](const std::map<std::string, std::int64_t>&) {}); } },
        { [](Environment& env) { env.function("F", { "x" }, [](const Value&) {}); } },
        { [](Environment& env) { env.function("F", { "Any x" }, [](std::int64_t) {}); } },
        { [](Environment& env) { (void)env.procedure<void(std::int64_t)>("P", { "x" }); } },
        { [](Environment& env) { (void)env.procedure<void(double)>("P", { "x" }); } },
        { [](Environment& env) { env.enumeration<std::byte>("E", {}); } },
    };
    std::set<std::uint64_t> fingerprints;
    for (const auto& changes : environments) {
        EXPECT_TRUE(fingerprints.insert(fingerprintOf(changes)).second) << fingerprints.size();
    }
}

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <thread>
#include "ScriptFolderTest.hpp"
#include "script/library/Process.hpp"

namespace fs = std::filesystem;
using namespace fbide::script;
using namespace fbide::script::test;

namespace {

/// Commands for the shell of the system.
#ifdef _WIN32
constexpr std::string_view kShowVariable = "echo %FBIDE_TEST%";
constexpr std::string_view kShowFile = "type";
constexpr std::string_view kWait = "ping -n 30 127.0.0.1";
#else
constexpr std::string_view kShowVariable = "echo $FBIDE_TEST";
constexpr std::string_view kShowFile = "cat";
constexpr std::string_view kWait = "sleep 30";
#endif

} // namespace

class ScriptProcessTests : public ScriptFolderTest {
protected:
    /// Output of a script without CR, as only some programs write them.
    [[nodiscard]] auto run(const std::string& source) const -> std::string {
        auto output = ScriptFolderTest::run(source);
        std::erase(output, '\r');
        return output;
    }
};

TEST_F(ScriptProcessTests, OutputGoesToTheScript) {
    EXPECT_EQ(run("Print \"a\" : Shell \"echo one\" : Print \"b\""), "a\none\nb\n");
    EXPECT_EQ(run("Shell \"echo two>&2\""), "two\n");
    EXPECT_EQ(run("Print Shell(\"\")"), " 0\n");
}

TEST_F(ScriptProcessTests, ExitCodesAreOnlyReturned) {
    EXPECT_EQ(run("Shell \"exit 3\" : Print \"next\"; Shell(\"exit 4\")"), "next 4\n");
}

TEST_F(ScriptProcessTests, NotStartingIsAFailure) {
    EXPECT_EQ(run("Print 1\nExec \"no-such-program\", \"\"\nPrint 2"), " 1\nerror 2: Can't start 'no-such-program': no such program\n");
    EXPECT_EQ(run("Print Exec(\"no-such-program\", \"\"); Exec(\"\", \"\"); Exec(\".\", \"\")"), "-1-1-1\n");
    write("text.exe", "this is no program");
    EXPECT_NE(run("Exec \"text.exe\", \"\""), "");
}

TEST_F(ScriptProcessTests, StartsInTheCurrentFolder) {
    EXPECT_EQ(run("MkDir \"sub\" : ChDir \"sub\" : Shell \"echo x> made.txt\" : Print FileExists(\"made.txt\")"), "-1\n");
    EXPECT_TRUE(exists("sub/made.txt"));
}

TEST_F(ScriptProcessTests, PassesVariables) {
    EXPECT_EQ(run("SetEnviron \"FBIDE_TEST=a b\" : Shell \"" + std::string { kShowVariable } + "\""), "a b\n");
}

TEST_F(ScriptProcessTests, LongOutput) {
    std::string text;
    while (text.size() < 10'000'000) {
        text += "a line of text\n";
    }
    write("long.txt", text);
    EXPECT_TRUE(run("Shell \"" + std::string { kShowFile } + " long.txt\"") == text);
}

/// A program must not get the pipes of one that starts at the same time. It
/// would keep them open, and the other script would wait for both.
TEST_F(ScriptProcessTests, ProgramsOfSeveralScripts) {
    std::vector<std::thread> threads;
    for (int number = 0; number < 6; number++) {
        threads.emplace_back([&, number] {
            const auto text = "text " + std::to_string(number);
            for (int round = 0; round < 5; round++) {
                EXPECT_EQ(run("Shell \"echo " + text + "\""), text + "\n");
            }
        });
    }
    std::ranges::for_each(threads, &std::thread::join);
}

TEST_F(ScriptProcessTests, PipesReadAndWrite) {
    write("in.txt", "b\na\n");
    EXPECT_EQ(run("Dim s As String\nOpen Pipe \"" + std::string { kShowFile } + " in.txt\" For Input As #1\nWhile Not Eof(1) : Line Input #1, s : Print \"[\"; s; \"]\"; : Wend\nClose #1"), "[b][a]");
    EXPECT_EQ(run("Open Pipe \"sort\" For Output As #1\nPrint #1, \"d\" : Print #1, \"c\"\nPrint \"before\"\nClose #1\nPrint \"after\""), "before\nc\nd\nafter\n");
    // The end of the script closes it as well.
    EXPECT_EQ(run("Open Pipe \"sort\" For Output As #1\nPrint #1, \"d\" : Print #1, \"c\""), "c\nd\n");
    EXPECT_EQ(run("Open Pipe \"echo x\" For Input As #1\nPrint #1, 5"), "error 2: Can't use 'Print #': 'echo x' is open for reading\n");
    EXPECT_EQ(run("Open Pipe \"sort > out.txt\" For Output As #1\nFor i As Integer = 1 To 30000 : Print #1, \"0123456789\" : Next"), "");
    EXPECT_GE(read("out.txt").size(), 330'000U);
}

TEST_F(ScriptProcessTests, ProgramsInTheFolderOfTheScript) {
#ifdef _WIN32
    fs::copy_file(environmentVariable("COMSPEC"), m_folder / "my tool.exe");
    constexpr std::string_view kArguments = "/c exit 5";
#else
    write("my tool", "#!/bin/sh\nexit $1\n");
    fs::permissions(m_folder / "my tool", fs::perms::owner_all);
    constexpr std::string_view kArguments = "5";
#endif
    EXPECT_EQ(run("Print Exec(\"my tool\", \"" + std::string { kArguments } + "\"); Exec(\"./my tool\", \"" + std::string { kArguments } + "\")"), " 5 5\n");
}

TEST_F(ScriptProcessTests, FindsPrograms) {
#ifdef _WIN32
    const std::string separator = ";";
    const std::string file = "tool.exe";
#else
    const std::string separator = ":";
    const std::string file = "tool";
#endif
    write("bin/" + file, "");
    fs::permissions(m_folder / "bin" / file, fs::perms::owner_all);
    const auto expected = m_folder / "bin" / file;
    const auto path = "relative" + separator + separator + fromPath(m_folder / "no") + separator + fromPath(m_folder / "bin");
    EXPECT_EQ(findProgram("tool", m_folder, path), expected);
    EXPECT_EQ(findProgram(file, m_folder, path), expected);
    EXPECT_EQ(findProgram("bin/tool", m_folder, ""), expected);
    EXPECT_EQ(findProgram("tool", m_folder, ""), std::nullopt);
    EXPECT_EQ(findProgram("sub/tool", m_folder, path), std::nullopt);
    EXPECT_EQ(findProgram("bin", m_folder, path), std::nullopt);
}

TEST_F(ScriptProcessTests, SplitsArguments) {
    using Arguments = std::vector<std::string>;
    EXPECT_EQ(splitArguments("  a  b\tc "), (Arguments { "a", "b", "c" }));
    EXPECT_EQ(splitArguments(R"("a b" c"d e"f "")"), (Arguments { "a b", "cd ef", "" }));
    EXPECT_EQ(splitArguments(R"(\"a \\ \n "\"")"), (Arguments { "\"a", "\\", "\\n", "\"" }));
    EXPECT_TRUE(splitArguments("").empty());
}

TEST_F(ScriptProcessTests, Cancelling) {
    using Clock = std::chrono::steady_clock;
    for (const auto& source : { "Shell \"" + std::string { kWait } + "\"", std::string { "Sleep 30000" } }) {
        std::atomic<bool> cancelled = false;
        std::thread stopper { [&] {
            std::this_thread::sleep_for(std::chrono::milliseconds { 300 });
            cancelled = true;
        } };
        const auto start = Clock::now();
        const auto outcome = runScript(source + " : Print \"next\"", makeEnvironment(), { .folder = m_folder, .cancelled = &cancelled });
        stopper.join();
        EXPECT_TRUE(outcome.result.isCancelled) << source;
        EXPECT_FALSE(outcome.output.contains("next")) << source;
        EXPECT_LT(Clock::now() - start, std::chrono::seconds { 5 }) << source;
        // Windows keeps the folder while a program that was started in it runs.
        std::error_code error;
        fs::remove(m_folder, error);
        EXPECT_FALSE(error) << source << ": " << error.message();
        fs::create_directory(m_folder);
    }
}

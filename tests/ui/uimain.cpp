//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <sstream>
#include <thread>
#include <wx/app.h>
#include <wx/frame.h>
#include <wx/log.h>
#include <gtest/gtest.h>

namespace {
// GUI test harness. Uses wxApp (not wxAppConsole) so wx GUI controls
// (wxStyledTextCtrl, etc.) can be instantiated with a real wx parent.
// A hidden top-level wxFrame is created in OnInit and reachable from
// tests via wxTheApp->GetTopWindow().
class UiTestApp final : public wxApp {
public:
    auto OnInit() -> bool override {
        wxImage::AddHandler(new wxPNGHandler); // as App does
        wxImage::AddHandler(new wxICOHandler);
        return true;
    }

private:
    wxFrame* m_frame = nullptr;
};
} // namespace
wxIMPLEMENT_APP_NO_MAIN(UiTestApp);

class WxTestEnvironment : public ::testing::Environment {
public:
    void SetUp() override {
        int argc = 0;
        wxEntryStart(argc, static_cast<char**>(nullptr));
        if (!wxTheApp || !wxTheApp->CallOnInit()) {
            throw std::runtime_error("wxWidgets init failed");
        }
        // Silence wxWidgets logging for the whole test run: no stderr noise
        // and no modal wxLogGui dialogs that would block the
        // wxUIActionSimulator input pump.
        wxLog::EnableLogging(false);
    }

    void TearDown() override {
        wxTheApp->OnExit();
        wxEntryCleanup();
    }
};

// Plays the part of a compiler for the tests of AsyncProcess: writes `count` lines
// to each of stdout and stderr, in turns, and creates the file `done` at the end.
// With a count of 0 it never stops.
auto writeOutput(const int count, const char* done) -> int {
    for (int line = 1; count == 0 || line <= count; line++) {
        std::fprintf(stdout, "out %d gr\xC3\xBC\xC3\x9F \xE6\x97\xA5\xE6\x9C\xAC\n", line);
        std::fprintf(stderr, "err %d gr\xC3\xBC\xC3\x9F \xE6\x97\xA5\xE6\x9C\xAC\n", line);
    }
    std::fputs("no line end", stdout);
    std::ofstream { done } << "done";
    return 7;
}

auto readFile(const std::string& path) -> std::string {
    std::ifstream in(path, std::ios::binary);
    return { std::istreambuf_iterator(in), {} };
}

// Add a line to the file order.txt in the current folder, if a test has created it.
void noteCall(const std::string& text) {
    if (std::filesystem::exists("order.txt")) {
        std::ofstream("order.txt", std::ios::app | std::ios::binary) << text << "\n";
    }
}

// Plays the part of fbc for one module. The object is a copy of the source, so that the
// linker knows it, too. The source says what happens:
//   #include "file"  is listed for -showincludes
//   'error           fails with a message for that line
//   'warning         only gives a message
//   'wait            creates "<source>.started", and goes on when "<source>.go" is there
// For a resource script 'error has the form of GoRC, and an old object is an error as for fbc.
auto compileModule(const std::vector<std::string>& arguments, const std::string& object) -> int {
    const auto& source = arguments.back();
    const bool isResource = source.ends_with(".rc");
    if (isResource && std::filesystem::exists(object)) {
        return 1;
    }
    noteCall("compile " + source);
    const auto text = readFile(source);
    std::istringstream in(text);
    std::string line;
    int result = 0;
    for (int number = 1; std::getline(in, line); number++) {
        std::erase(line, '\r');
        if (line.starts_with("#include ") && std::ranges::find(arguments, "-showincludes") != arguments.end()) {
            std::printf(" |  %s\n", line.substr(10, line.size() - 11).c_str());
        } else if (line == "'error") {
            if (isResource) {
                std::printf("\nError!\nLine %d of Resource Script (%s):-\nbroken\n\n", number, source.c_str());
            } else {
                std::printf("%s(%d) error 1: broken\n", source.c_str(), number);
            }
            result = 1;
        } else if (line == "'warning") {
            std::printf("%s(%d) warning 1(0): doubtful\n", source.c_str(), number);
        } else if (line == "'wait") {
            std::ofstream { source + ".started" };
            while (!std::filesystem::exists(source + ".go")) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        }
    }
    if (result == 0) {
        std::ofstream(object, std::ios::binary) << text;
    }
    return result;
}

// What the lines with #cmdline in the files among `arguments` have between the quotes.
auto readCmdlines(const std::vector<std::string>& arguments) -> std::vector<std::string> {
    std::vector<std::string> lines;
    for (const auto& argument : arguments) {
        if (argument.ends_with(".bas")) {
            std::istringstream in(readFile(argument));
            for (std::string line; std::getline(in, line);) {
                if (line.starts_with("#cmdline \"")) {
                    lines.push_back(line.substr(10, line.rfind('"') - 10));
                }
            }
        }
    }
    return lines;
}

// Plays the part of make. It writes a line to order.txt for each call, and does what the rules say:
//   clean     deletes the program, which it knows from the environment
//   nothing   does nothing
//   fails     fails with a message for a file, as it does when fbc fails
//   others, and none  create the program, with a warning from another folder
auto make(const std::vector<std::string>& arguments) -> int {
    std::string all = "make";
    for (const auto& argument : arguments) {
        all += " " + argument;
    }
    noteCall(all);
    wxString value;
    const bool isKnown = wxGetEnv("FBIDE_OUTPUT", &value);
    const auto output = std::filesystem::path(value.ToStdString());
    const std::string rule = arguments.empty() || arguments.back().starts_with("-") ? "" : arguments.back();
    if (!isKnown || rule == "nothing") {
        return 0;
    }
    if (rule == "fails") {
        std::puts("main.bas(1) error 1: broken");
        std::puts("make: *** [Makefile:3: all] Error 1");
        return 2;
    }
    if (rule == "clean") {
        std::filesystem::remove(output);
        return 0;
    }
    std::printf("make[1]: Entering directory '%s/src'\n", std::filesystem::current_path().generic_string().c_str());
    std::puts("util.bas(1) warning 1(0): doubtful");
    std::printf("make[1]: Leaving directory '%s/src'\n", std::filesystem::current_path().generic_string().c_str());
    std::filesystem::create_directories(output.parent_path());
    std::ofstream { output } << "made";
    return 0;
}

// Plays the part of fbc for the tests of builds: tells a target, compiles modules, tells the
// #cmdline lines, and creates the output of a build with its own arguments in it, one per line. An object with
// 'gone in it can't be linked. Accepts nothing else.
auto compile(std::vector<std::string> arguments) -> int {
    const auto valueOf = [&](const std::string_view option, std::string value) { // the last one counts
        for (std::size_t index = 1; index < arguments.size(); index++) {
            if (arguments[index - 1] == option) {
                value = arguments[index];
            }
        }
        return value;
    };
    if (std::ranges::find(arguments, "-v") != arguments.end()) {
        const auto target = valueOf("-target", "win64");
        std::puts("FreeBASIC Compiler - Version 1.10.1 (fake)");
        std::printf("target:       %s, x86-64, 64bit\nFBDEF __FB_%s__\n", target.c_str(), target == "win64" ? "WIN32" : "LINUX");
        return 0;
    }
    if (std::ranges::find(arguments, "-pp") != arguments.end()) {
        noteCall("ask");
        std::ofstream out(valueOf("-o", ""), std::ios::binary);
        for (const auto& line : readCmdlines(arguments)) {
            out << "#cmdline \"" << line << "\"\n";
        }
        return 0;
    }
    if (std::ranges::find(arguments, "-c") != arguments.end()) {
        return compileModule(arguments, valueOf("-o", ""));
    }
    if (valueOf("-z", "") != "nocmdline") {
        for (const auto& line : readCmdlines(arguments)) {
            std::istringstream words(line);
            for (std::string word; words >> word;) {
                arguments.push_back(word);
            }
        }
    }
    if (const auto output = valueOf("-x", ""); !output.empty()) {
        noteCall("link");
        for (const auto& argument : arguments) {
            if (argument.ends_with(".o") && readFile(argument).contains("'gone")) {
                std::printf("C:\\fb\\bin\\ld.exe: %s:fake:(.text+0x9): undefined reference to `gone'\n", argument.c_str());
                return 1;
            }
        }
        std::ofstream out(output, std::ios::binary);
        for (const auto& argument : arguments) {
            out << argument << "\n";
        }
        return 0;
    }
    std::puts("fake fbc");
    return arguments.front() == "--version" ? 0 : 1;
}

// Plays the part of a program: writes the folder it runs in and its arguments to `file`. An argument
// like "exit=3" has the exit code.
auto recordRun(const std::string& file, const std::vector<std::string>& arguments) -> int {
    std::ofstream out(file);
    out << std::filesystem::current_path().generic_string() << "\n";
    int result = 0;
    for (const auto& argument : arguments) {
        out << argument << "\n";
        if (argument.starts_with("exit=")) {
            result = std::atoi(argument.c_str() + 5);
        }
    }
    return result;
}

auto main(int argc, char** argv) -> int {
    if (argc == 4 && std::string_view(argv[1]) == "--write-output") {
        return writeOutput(std::atoi(argv[2]), argv[3]);
    }
    if (argc > 2 && std::string_view(argv[1]) == "--record-run") {
        return recordRun(argv[2], { argv + 3, argv + argc });
    }
    if (argc > 1 && std::string_view(argv[1]) == "--fake-make") {
        return make({ argv + 2, argv + argc });
    }
    if (argc > 1 && !std::string_view(argv[1]).starts_with("--gtest")) {
        return compile({ argv + 1, argv + argc });
    }
    ::testing::InitGoogleTest(&argc, argv);
    ::testing::AddGlobalTestEnvironment(new WxTestEnvironment);
    return RUN_ALL_TESTS();
}

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
// The samples are output of fbc 1.10.1 on Windows, with shorter paths.
//
#include <gtest/gtest.h>
#include "compiler/FbcOutput.hpp"
#include "document/DocumentPath.hpp"

using namespace fbide;
namespace fs = std::filesystem;

namespace {

#ifdef __WXMSW__
const fs::path kRoot = "C:/proj";
#else
const fs::path kRoot = "/proj";
#endif

/// `name` as the parser resolves it, when fbc ran in `kRoot`.
auto at(const std::string& name) -> fs::path {
    return (kRoot / name).lexically_normal();
}

auto parse(const wxString& line) -> FbcMessage {
    return parseFbcLine(line, kRoot);
}

auto lines(const std::initializer_list<const char*> text) -> wxArrayString {
    wxArrayString result;
    for (const auto* line : text) {
        result.Add(wxString::FromUTF8(line));
    }
    return result;
}

} // namespace

// ---------------------------------------------------------------------------
// Messages
// ---------------------------------------------------------------------------

TEST(FbcOutputTests, ParsesError) {
    const auto msg = parse(R"(src\err.bas(2) error 42: Variable not declared, foo in 'a = foo(1)')");
    EXPECT_EQ(msg.severity, FbcSeverity::Error);
    EXPECT_EQ(msg.file, at(R"(src\err.bas)"));
    EXPECT_EQ(msg.line, 2);
    EXPECT_EQ(msg.number, 42);
    EXPECT_EQ(msg.text, "Variable not declared, foo in 'a = foo(1)'");
}

TEST(FbcOutputTests, ParsesWarningWithLevel) {
    const auto msg = parse(R"(src\warn.bas(3) warning 4(2): Suspicious pointer assignment)");
    EXPECT_EQ(msg.severity, FbcSeverity::Warning);
    EXPECT_EQ(msg.file, at(R"(src\warn.bas)"));
    EXPECT_EQ(msg.line, 3);
    EXPECT_EQ(msg.number, 4);
    EXPECT_EQ(msg.text, "Suspicious pointer assignment");
}

TEST(FbcOutputTests, ParsesMessageWithoutLine) {
    const auto msg = parse(R"(src\util.bas() error 26: File access error, newdir/util.c)");
    EXPECT_EQ(msg.severity, FbcSeverity::Error);
    EXPECT_EQ(msg.file, at(R"(src\util.bas)"));
    EXPECT_EQ(msg.line, -1);
    EXPECT_EQ(msg.number, 26);
    EXPECT_EQ(msg.text, "File access error, newdir/util.c");
}

TEST(FbcOutputTests, KeepsParenthesesOfFolder) {
    const auto msg = parse(R"(C:\d (x86)\e.bas(1) error 42: Variable not declared, x in 'x = nope(1)')");
    EXPECT_EQ(msg.severity, FbcSeverity::Error);
    EXPECT_EQ(msg.file, at(R"(C:\d (x86)\e.bas)"));
    EXPECT_EQ(msg.line, 1);
    EXPECT_EQ(msg.text, "Variable not declared, x in 'x = nope(1)'");
}

TEST(FbcOutputTests, KeepsParenthesesOfFileName) {
    const auto msg = parse(R"(d (x86)\a(1).bas(3) error 1: x)");
    EXPECT_EQ(msg.file, at(R"(d (x86)\a(1).bas)"));
    EXPECT_EQ(msg.line, 3);
    EXPECT_EQ(msg.number, 1);
    EXPECT_EQ(msg.text, "x");
}

TEST(FbcOutputTests, TextMayContainParenthesesAndColons) {
    const auto msg = parse(R"x(src\mix.bas(8) error 9: Expected expression, found 'nope' in 'print  "(a): b" & nope(1) error 2: ')x");
    EXPECT_EQ(msg.file, at(R"(src\mix.bas)"));
    EXPECT_EQ(msg.line, 8);
    EXPECT_EQ(msg.number, 9);
    EXPECT_EQ(msg.text, R"x(Expected expression, found 'nope' in 'print  "(a): b" & nope(1) error 2: ')x");
}

TEST(FbcOutputTests, KeepsAbsoluteUnixPath) {
    const auto msg = parse("/home/me/my app (old)/main.bas(12) error 42: Variable not declared, x");
    EXPECT_EQ(msg.file, at("/home/me/my app (old)/main.bas"));
    EXPECT_EQ(msg.line, 12);
}

TEST(FbcOutputTests, NormalisesPath) {
    EXPECT_EQ(parse("src/../inc/a.bi(1) error 1: x").file, at("inc/a.bi"));
}

TEST(FbcOutputTests, KeepsNonAsciiNames) {
    const auto msg = parse(wxString::FromUTF8("s\xc3\xbc"
                                              "d.bas(1) error 1: \xc3\xa4"));
    EXPECT_EQ(msg.file, kRoot / toFsPath(wxString::FromUTF8("s\xc3\xbc"
                                                            "d.bas")));
    EXPECT_EQ(msg.text, wxString::FromUTF8("\xc3\xa4"));
}

TEST(FbcOutputTests, OtherLinesKeepTheirText) {
    const auto samples = lines({
        R"(C:\fb\bin\win64\ld.exe: obj/undef.o:fake:(.text+0x9): undefined reference to `NOPE')",
        R"(C:\fb\bin\win64\ld.exe: cannot find -lnolib)",
        R"(error 81: Invalid command-line option, "-foo")",
        "src/multi.bas",
        " |  inc\\util.bi",
        "print (1) error 2 of 3",
        "(1) error 2: no file",
        "a.bas(1) error : no number",
        "\ttext with a tab",
    });
    for (const auto& line : samples) {
        const auto msg = parse(line);
        EXPECT_EQ(msg.severity, FbcSeverity::None) << line;
        EXPECT_TRUE(msg.file.empty()) << line;
        EXPECT_EQ(msg.line, -1) << line;
        EXPECT_EQ(msg.number, -1) << line;
        EXPECT_EQ(msg.text, line);
    }
}

// ---------------------------------------------------------------------------
// -showincludes
// ---------------------------------------------------------------------------

TEST(FbcOutputTests, ListsIncludedFilesOnce) {
    // nested, skipped by `#include once`, spaces in the name, a system header
    const auto output = lines({
        "src/multi.bas",
        R"( |  inc\util.bi)",
        R"( |   |  inc\deep.bi)",
        R"( |  (inc\util.bi))",
        R"( |  (inc\deep.bi))",
        R"( |  my inc\my file.bi)",
        R"( |  C:\fb\inc\windows.bi)",
        R"( |   |  C:\fb\inc\crt\stdarg.bi)",
        R"( |   |  C:\fb\inc\win\windef.bi)",
        R"( |   |   |  C:\fb\inc\win\_mingw.bi)",
        R"( |   |   |   |  (C:\fb\inc\win\_mingw.bi))",
        R"( |  (C:\fb\inc\windows.bi))",
    });
    const auto includes = parseFbcIncludes(output, kRoot, "src/multi.bas");

    const std::vector<fs::path> expected {
        at(R"(inc\util.bi)"),
        at(R"(inc\deep.bi)"),
        at(R"(my inc\my file.bi)"),
        at(R"(C:\fb\inc\windows.bi)"),
        at(R"(C:\fb\inc\crt\stdarg.bi)"),
        at(R"(C:\fb\inc\win\windef.bi)"),
        at(R"(C:\fb\inc\win\_mingw.bi)"),
    };
    EXPECT_EQ(includes.files, expected);
    EXPECT_TRUE(includes.other.empty());
}

TEST(FbcOutputTests, LeavesOutMissingFilesAndKeepsMessages) {
    const auto output = lines({
        "src/missing.bas",
        R"( |  inc\util.bi)",
        R"( |   |  inc\deep.bi)",
        " |  nope.bi (not found in include dirs)",
        R"(src\missing.bas(2) error 23: File not found, "nope.bi" in '#include "nope.bi"')",
    });
    const auto includes = parseFbcIncludes(output, kRoot, "src/missing.bas");

    EXPECT_EQ(includes.files, (std::vector<fs::path> { at(R"(inc\util.bi)"), at(R"(inc\deep.bi)") }));
    ASSERT_EQ(includes.other.size(), 1U);
    EXPECT_EQ(includes.other[0], output[4]);
}

TEST(FbcOutputTests, FindsTreeLinesBetweenMessages) {
    // `#print` output and an error in an included file come in the middle of the tree.
    const auto output = lines({
        "src/mix.bas",
        "| pipe",
        R"( |  inc\bad.bi)",
        R"(C:\proj\inc\bad.bi(1) error 42: Variable not declared, nope in 'dim shared bad as integer = nope')",
        R"( |  inc\deep.bi)",
        R"(src\mix.bas(7) warning 4(2): Suspicious pointer assignment)",
        R"(src\mix.bas(9) error 3: Expected End-of-Line, found '|' in 'print s |  |')",
    });
    const auto includes = parseFbcIncludes(output, kRoot, "src/mix.bas");

    EXPECT_EQ(includes.files, (std::vector<fs::path> { at(R"(inc\bad.bi)"), at(R"(inc\deep.bi)") }));
    ASSERT_EQ(includes.other.size(), 4U);
    EXPECT_EQ(includes.other[0], output[1]);
    EXPECT_EQ(includes.other[1], output[3]);
    EXPECT_EQ(includes.other[2], output[5]);
    EXPECT_EQ(includes.other[3], output[6]);
}

TEST(FbcOutputTests, LeavesOutTheSource) {
    const auto source = at("src/a.bas");
    const auto output = lines({ "src/a.bas", " |  src/../src/a.bas", " |  src/b.bi" });
    const auto includes = parseFbcIncludes(output, kRoot, source);

    EXPECT_EQ(includes.files, std::vector<fs::path> { at("src/b.bi") });
    EXPECT_TRUE(includes.other.empty());
}

#ifdef __WXMSW__
TEST(FbcOutputTests, IgnoresCaseOfFileNamesOnWindows) {
    const auto output = lines({ R"(SRC\A.bas)", R"( |  inc\b.bi)", R"( |  C:\PROJ\Inc\B.BI)" });
    const auto includes = parseFbcIncludes(output, kRoot, "src/a.bas");

    EXPECT_EQ(includes.files, std::vector<fs::path> { at(R"(inc\b.bi)") });
    EXPECT_TRUE(includes.other.empty());
}
#endif

TEST(FbcOutputTests, NoIncludes) {
    const auto includes = parseFbcIncludes(lines({ "src/a.bas" }), kRoot, "src/a.bas");
    EXPECT_TRUE(includes.files.empty());
    EXPECT_TRUE(includes.other.empty());
}

// ---------------------------------------------------------------------------
// The linker
// ---------------------------------------------------------------------------

namespace {
auto parseLink(const wxString& line) -> FbcMessage {
    const LinkedObjects objects {
        .folder = ".fbide/build/x/obj/",
        .sources = {
            { "main-a1.o", at("main.bas") },
            { "my.obj-b2.o", at("src/my.obj.bas") },
            { spellingKey(at("main.bas")), at("main.bas") },
        },
    };
    return parseLinkerLine(line, kRoot, objects);
}
} // namespace

TEST(FbcOutputTests, LinkerErrorNamesTheSource) {
    auto msg = parseLink(R"(C:\my fb\bin\win64\ld.exe: .fbide/build/x/obj/my.obj-b2.o:fake:(.text+0x9): undefined reference to `gone')");
    EXPECT_EQ(msg.severity, FbcSeverity::Error);
    EXPECT_EQ(msg.file, at("src/my.obj.bas"));
    EXPECT_EQ(msg.line, -1);
    EXPECT_EQ(msg.text, "undefined reference to `gone'");

    msg = parseLink(".fbide/build/x/obj/main-a1.o:fake:(.text+0x0): multiple definition of `DUP'; .fbide/build/x/obj/my.obj-b2.o:fake:(.text+0x14): first defined here");
    EXPECT_EQ(msg.severity, FbcSeverity::Error);
    EXPECT_EQ(msg.file, at("main.bas"));
    EXPECT_EQ(msg.text.BeforeFirst(';'), "multiple definition of `DUP'");
    EXPECT_TRUE(msg.text.Contains("my.obj.bas:fake") && !msg.text.Contains(".fbide")) << msg.text;
}

TEST(FbcOutputTests, LinkerErrorWithDebugInformation) {
    auto msg = parseLink("/usr/bin/ld: .fbide/build/x/obj/main-a1.o: in function `HELLO':");
    EXPECT_EQ(msg.severity, FbcSeverity::None); // the next line has the error
    EXPECT_EQ(msg.file, at("main.bas"));
    EXPECT_EQ(msg.text, "in function `HELLO':");

#ifdef __WXMSW__
    msg = parseLink(R"(C:\proj/MAIN.BAS:3: undefined reference to `gone')");
#else
    msg = parseLink("/proj/main.bas:3: undefined reference to `gone'");
#endif
    EXPECT_EQ(msg.severity, FbcSeverity::Error);
    EXPECT_EQ(msg.file, at("main.bas"));
    EXPECT_EQ(msg.line, 3);
    EXPECT_EQ(msg.text, "undefined reference to `gone'");
}

TEST(FbcOutputTests, OtherLinesOfTheLinker) {
    auto msg = parseLink(R"(C:\fb\bin\win64\ld.exe: cannot find -lnolib)");
    EXPECT_EQ(msg.severity, FbcSeverity::Error);
    EXPECT_TRUE(msg.file.empty());
    EXPECT_EQ(msg.text, "cannot find -lnolib");
    msg = parseLink("ld.exe: cannot find .fbide/build/x/obj/main-a1.o: No such file or directory");
    EXPECT_EQ(msg.text, "cannot find main.bas: No such file or directory");
    msg = parseLink(".fbide/build/x/obj/other.o: text"); // none of ours
    EXPECT_TRUE(msg.file.empty());
    EXPECT_EQ(msg.text, ".fbide/build/x/obj/other.o: text");
    msg = parseLink("linking failed: 12");
    EXPECT_EQ(msg.severity, FbcSeverity::None);
    EXPECT_EQ(msg.text, "linking failed: 12");
}

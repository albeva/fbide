//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ScriptFolderTest.hpp"

namespace fs = std::filesystem;
using namespace fbide::script;
using namespace fbide::script::test;

namespace {

/// Line end that scripts write.
#ifdef _WIN32
const std::string kLineEnd = "\r\n";
#else
const std::string kLineEnd = "\n";
#endif

} // namespace

class ScriptFileStatementTests : public ScriptFolderTest {};

/// The scripts in `files/` print the same as with FreeBASIC 1.10.1, which made
/// the `.out` files.
TEST_F(ScriptFileStatementTests, SamplesPrintWhatFreeBasicPrints) {
    int count = 0;
    for (const auto& entry : fs::directory_iterator { fs::path { FBIDE_TEST_DATA_DIR } / "script" / "files" }) {
        if (entry.path().extension() != ".txt") {
            continue;
        }
        const auto readText = [](const fs::path& path) {
            std::ifstream stream { path, std::ios::binary };
            std::string text { std::istreambuf_iterator<char> { stream }, {} };
            std::erase(text, '\r');
            return text;
        };
        const auto name = entry.path().stem().string();
        const auto folder = m_folder / name;
        fs::create_directory(folder);
        auto output = runScript(readText(entry.path()), makeEnvironment(), { .folder = folder }).output;
        std::erase(output, '\r'); // From other programs.
        EXPECT_EQ(output, readText(fs::path { entry.path() }.replace_extension(".out"))) << name;
        count++;
    }
    EXPECT_GE(count, 4);
}

TEST_F(ScriptFileStatementTests, WritesLines) {
    EXPECT_EQ(run("Open \"a.txt\" For Output As #1\nPrint #1, \"a\"; 1, True\nWrite #1, \"b\", 2\nPrint #1,\nClose #1"), "");
    EXPECT_EQ(read("a.txt"), "a 1           true" + kLineEnd + "\"b\",2" + kLineEnd + kLineEnd);
    EXPECT_EQ(run("Open \"a.txt\" For Append As #1 : Print #1, \"end\"; : Close"), "");
    EXPECT_TRUE(read("a.txt").ends_with("2" + kLineEnd + kLineEnd + "end"));
    EXPECT_EQ(run("Open \"a.txt\" For Output As #1"), "");
    EXPECT_EQ(read("a.txt"), "");
}

TEST_F(ScriptFileStatementTests, WritesBytes) {
    EXPECT_EQ(run("Open \"a.bin\" For Binary As #1\nDim n As Integer = 258, b(1) As Boolean = {True, False}, d As Double = 1\nPut #1, , n : Put #1, , b() : Put #1, , d : Put #1, 20, \"x\""), "");
    const std::string expected { "\x02\x01\0\0\0\0\0\0\x01\0\0\0\0\0\0\0\xF0\x3F\0x", 20 };
    EXPECT_EQ(read("a.bin"), expected);
}

TEST_F(ScriptFileStatementTests, FilesAreClosedAtTheEnd) {
    for (const std::string_view ending : { "", "End 0", "Print 1 \\ CInt(\"0\")" }) {
        const auto outcome = run("Open \"a.txt\" For Output As #1\nPrint #1, \"text\";\n" + std::string { ending });
        EXPECT_EQ(outcome.empty(), !ending.starts_with("Print")) << outcome;
        EXPECT_EQ(read("a.txt"), "text") << ending;
        EXPECT_TRUE(fs::remove(m_folder / "a.txt")) << ending;
    }
    // Each run has its own files.
    write("a.txt", "a");
    EXPECT_EQ(run("Print FreeFile : Open \"a.txt\" For Input As #1 : Print FreeFile"), " 1\n 2\n");
    EXPECT_EQ(run("Print FreeFile"), " 1\n");
}

TEST_F(ScriptFileStatementTests, IgnoredFailuresStopTheScript) {
    write("a.txt", "a");
    EXPECT_EQ(run("Print 1\nOpen \"no.txt\" For Input As #1\nPrint 2"), " 1\nerror 2: Can't open 'no.txt': no such file or folder\n");
    EXPECT_EQ(run("If Open(\"no.txt\" For Input As #1) <> 0 Then Print \"no file\""), "no file\n");
    EXPECT_EQ(run("Open \".\" For Input As #1"), "error 1: Can't open '.': it is a folder\n");
    EXPECT_EQ(run("Open \"a.txt\" For Input As #0"), "error 1: Can't open 'a.txt': the number of a file has to be between 1 and 255, not 0\n");
    EXPECT_EQ(run("Open \"a.txt\" For Input As #1\nOpen \"b.txt\" For Output As #1"), "error 2: Can't open 'b.txt': the number 1 is used by 'a.txt'\n");
    EXPECT_FALSE(exists("b.txt"));
    EXPECT_EQ(run("Open \"a.txt\" For Input Encoding \"utf16\" As #1"), "error 1: Can't open 'a.txt': the encoding has to be ascii or utf8, not 'utf16'\n");
    EXPECT_EQ(run("Close #3"), "error 1: Can't close a file: no file has the number 3\n");
    EXPECT_EQ(run("Seek #3, 1"), "error 1: Can't change the position: no file has the number 3\n");
    EXPECT_EQ(run("Open \"a.txt\" For Input As #1\nSeek #1, 0"), "error 2: Can't change the position in 'a.txt': a position has to be at least 1, not -1\n");
    EXPECT_EQ(run("Open \"a.txt\" For Input As #1\nPut #1, , \"x\""), "error 2: Can't write bytes to 'a.txt': it is open for reading\n");
}

TEST_F(ScriptFileStatementTests, WrongUseStopsTheScript) {
    write("a.txt", "a");
    EXPECT_EQ(run("Print #1, 5"), "error 1: Can't use 'Print #': no file has the number 1\n");
    EXPECT_EQ(run("Open \"a.txt\" For Input As #1\nPrint #1, 5"), "error 2: Can't use 'Print #': 'a.txt' is open for reading\n");
    EXPECT_EQ(run("Dim s As String\nOpen \"b.txt\" For Output As #1\nLine Input #1, s"), "error 3: Can't use 'Line Input #': 'b.txt' is open for writing\n");
    EXPECT_EQ(run("Dim s As String\nInput #1, s"), "error 2: Can't use 'Input #': no file has the number 1\n");
    EXPECT_EQ(run("Print Input(5, #1)"), "error 1: Can't use 'Input': no file has the number 1\n");
    EXPECT_EQ(run("Print Eof(1); Lof(1); Loc(1); Seek(1)"), "-1 0 0 0\n");
}

TEST_F(ScriptFileStatementTests, ReadsIntoAnyVariable) {
    write("a.txt", "1,2,x,3.5,true\nline\n");
    EXPECT_EQ(run("Type T\nname As String\nlist(2) As Integer\nEnd Type\nDim v(1) As T, d As Double, b As Boolean, i As Integer = 1\n"
                  "Open \"a.txt\" For Input As #1\nInput #1, v(1).list(i), v(1).list(i + 1), v(1).name, d, b\nLine Input #1, v(0).name\n"
                  "Print v(1).list(1); v(1).list(2); v(1).name; d; b; v(0).name"),
        " 1 2x 3.5trueline\n");
}

/// The number is calculated once, and before the values.
TEST_F(ScriptFileStatementTests, OrderOfEvaluation) {
    EXPECT_EQ(run("Open \"a.txt\" For Output As #1\nPrint #F(1), F(2); F(3);\nClose\nFunction F(n As Integer) As Integer\nPrint n;\nReturn n\nEnd Function"), " 1 2 3");
    EXPECT_EQ(read("a.txt"), " 2 3");
}

TEST_F(ScriptFileStatementTests, ReadsBothLineEnds) {
    write("a.txt", "a\r\nb\nc\rd\r\n\r\ne");
    EXPECT_EQ(run("Dim s As String\nOpen \"a.txt\" For Input As #1\nDo Until Eof(1) : Line Input #1, s : Print Len(s); : Loop"), " 1 1 3 0 1");
}

TEST_F(ScriptFileStatementTests, ReadsAndWritesTheSameFile) {
    EXPECT_EQ(run("Dim s As String\nOpen \"a.bin\" For Binary As #1\nPut #1, , \"abcdef\" : Put #1, 3, \"X\"\ns = Input(2, #1) : Put #1, , \"Y\" : Put #1, 1, \"Z\"\ns &= Input(9, #1)\nPrint s; Lof(1)"), "debXdeY 6\n");
    EXPECT_EQ(read("a.bin"), "ZbXdeY");
}

TEST_F(ScriptFileStatementTests, NamesOutsideTheCodePage) {
    const std::string name = "\xE6\x97\xA5\xE6\x9C\xAC.txt";
    EXPECT_EQ(run("Open \"" + name + "\" For Output As #1 : Print #1, \"x\"; : Close : Print Dir(\"*.txt\")"), name + "\n");
    EXPECT_EQ(read(name), "x");
}

TEST_F(ScriptFileStatementTests, FindsNames) {
    for (const auto* name : { "b.txt", "a.txt", "B.log", "none" }) {
        write(name, "");
    }
    fs::create_directory(m_folder / "folder.txt");
    const auto find = [&](const std::string& arguments) { return run("Dim f As String = Dir(" + arguments + ")\nWhile f <> \"\" : Print f; \" \"; : f = Dir() : Wend"); };
    EXPECT_EQ(find("\"*.txt\""), "a.txt b.txt ");
    EXPECT_EQ(find("\"*.*\""), "B.log a.txt b.txt none ");
    EXPECT_EQ(find("\"?.txt\""), "a.txt b.txt ");
    EXPECT_EQ(find("\"*\", fbDirectory"), ". .. folder.txt ");
    EXPECT_EQ(find("\"*.txt\", fbNormal Or fbDirectory"), "a.txt b.txt folder.txt ");
    EXPECT_EQ(find("\"no\""), "");
    EXPECT_EQ(find("\"" + fromPath(m_folder) + "/*.log\""), "B.log ");
    EXPECT_EQ(run("Print \"[\"; Dir(); \"]\""), "[]\n");
}

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ScriptFolderTest.hpp"
#include "script/Paths.hpp"

namespace fs = std::filesystem;
using namespace fbide::script;
using namespace fbide::script::test;

/// What `DeleteFolder` must refuse outside of the test's folder is tested without
/// deleting, in `ScriptPathTests`.
class ScriptFileLibraryTests : public ScriptFolderTest {};

TEST_F(ScriptFileLibraryTests, CurrentFolder) {
    write("sub/a.txt", "text");
    const auto before = fs::current_path();
    EXPECT_EQ(run("ChDir \"sub\"\nPrint ReadText(\"a.txt\")\nPrint CurDir"), "text\n" + fromPath(m_folder / "sub") + "\n");
    EXPECT_EQ(run("ChDir \"sub/\" : ChDir \"..\"\nPrint CurDir"), fromPath(m_folder) + "\n");
    EXPECT_EQ(fs::current_path(), before);
    EXPECT_EQ(run("ChDir \"nothing\""), "error 1: Can't change to the folder 'nothing': no such file or folder\n");
    EXPECT_EQ(run("ChDir \"sub/a.txt\""), "error 1: Can't change to the folder 'sub/a.txt': it isn't a folder\n");
    EXPECT_EQ(run("Print CurDir"), fromPath(m_folder) + "\n"); // Each run starts there again.
}

// ---------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------

TEST_F(ScriptFileLibraryTests, ReadsAndWritesBytes) {
    const std::string bytes { "a\r\nb\n\0\xff\xfe\r", 9 };
    write("in.bin", bytes);
    EXPECT_EQ(run("WriteText \"out.bin\", ReadText(\"in.bin\")\nPrint FileLen(\"out.bin\"); FileLen(\"nothing\")"), " 9 0\n");
    EXPECT_EQ(read("out.bin"), bytes);
    EXPECT_EQ(run("WriteText \"a.txt\", \"one\" : AppendText \"a.txt\", \"two\" : AppendText \"b.txt\", \"x\" : Print ReadText(\"a.txt\"); ReadText(\"b.txt\")"), "onetwox\n");
    EXPECT_EQ(run("WriteText \"a.txt\", \"\" : Print Len(ReadText(\"a.txt\"))"), " 0\n");
    EXPECT_EQ(run("Print 1; ReadText(\"nothing.txt\")"), " 1error 1: Can't read 'nothing.txt': no such file or folder\n");
    EXPECT_EQ(run("WriteText \"no/a.txt\", \"\""), "error 1: Can't write 'no/a.txt': no such file or folder\n");
    EXPECT_EQ(run("Print ReadText(\".\")"), "error 1: Can't read '.': it is a folder\n");
    EXPECT_EQ(run("Print WriteText(\".\", \"\")"), " 1\n");

    const std::string large(200'000, 'x');
    write("large.txt", large);
    EXPECT_EQ(run("WriteText \"copy.txt\", ReadText(\"large.txt\")"), "");
    EXPECT_EQ(read("copy.txt"), large);
}

TEST_F(ScriptFileLibraryTests, CopiesFiles) {
    write("a.txt", "new");
    write("b.txt", "old");
    fs::create_directory(m_folder / "folder");
    EXPECT_EQ(run("FileCopy \"a.txt\", \"b.txt\" : Print FileExists(\"b.txt\"); FileExists(\"folder\"); FileExists(\"c.txt\")"), "-1 0 0\n");
    EXPECT_EQ(read("b.txt"), "new");
    EXPECT_EQ(run("FileCopy \"missing.txt\", \"b.txt\""), "error 1: Can't copy 'missing.txt' to 'b.txt': no such file or folder\n");
    EXPECT_EQ(run("If FileCopy(\"missing.txt\", \"b.txt\") <> 0 Then Print \"skipped\""), "skipped\n");
    EXPECT_EQ(run("Print FileCopy(\"folder\", \"x\"); FileCopy(\"a.txt\", \"folder\"); FileCopy(\"a.txt\", \"no/a.txt\")"), " 1 1 1\n");
    EXPECT_EQ(read("b.txt"), "new");
}

TEST_F(ScriptFileLibraryTests, NamesOutsideTheCodePage) {
    const std::string name = "\xE6\x97\xA5\xE6\x9C\xAC.png";
    const std::string folder = "\xC3\xB5/";
    write(name, "picture");
    EXPECT_EQ(run("MkDir \"" + folder + "\" : FileCopy \"" + name + "\", \"" + folder + name + "\" : Dim f() As String : Print Glob(\"" + folder + "*\", f()); f(0)"), " 1" + folder + name + "\n");
    EXPECT_EQ(read(folder + name), "picture");
}

TEST_F(ScriptFileLibraryTests, CopiesOnlyWhatChanged) {
    const auto setAge = [&](const std::string_view name, const std::string_view other, const int hours) {
        fs::last_write_time(m_folder / toPath(name), fs::last_write_time(m_folder / toPath(other)) + std::chrono::hours { hours });
    };
    constexpr std::string_view copy = "CopyIfChanged \"a.txt\", \"b.txt\"";
    write("a.txt", "one");
    EXPECT_EQ(run(copy), "");
    EXPECT_EQ(read("b.txt"), "one");

    write("b.txt", "two"); // Same size and newer: nothing is written.
    setAge("b.txt", "a.txt", 1);
    EXPECT_EQ(run(copy), "");
    EXPECT_EQ(read("b.txt"), "two");

    setAge("b.txt", "a.txt", -1);
    EXPECT_EQ(run(copy), "");
    EXPECT_EQ(read("b.txt"), "one");

    write("a.txt", "longer");
    setAge("a.txt", "b.txt", -1);
    EXPECT_EQ(run(copy), "");
    EXPECT_EQ(read("b.txt"), "longer");

    EXPECT_EQ(run("CopyIfChanged \"no.txt\", \"b.txt\""), "error 1: Can't copy 'no.txt' to 'b.txt': no such file or folder\n");
}

TEST_F(ScriptFileLibraryTests, RenamesFiles) {
    write("a.txt", "a");
    write("b.txt", "b");
    write("folder/c.txt", "c");
    EXPECT_EQ(run("Print Name(\"a.txt\", \"b.txt\"); Name(\"no.txt\", \"c.txt\"); Name(\"a.txt\", \"folder\")"), "-1-1-1\n");
    EXPECT_EQ(read("a.txt") + read("b.txt"), "ab");
    EXPECT_EQ(run("Name \"a.txt\", \"b.txt\""), "error 1: Can't rename 'a.txt' to 'b.txt': 'b.txt' already exists\n");
    EXPECT_EQ(run("Name \"a.txt\", \"folder/a.txt\" : Name \"folder/\", \"moved\""), "");
    EXPECT_EQ(read("moved/a.txt") + read("moved/c.txt"), "ac");
    EXPECT_FALSE(exists("a.txt"));
    EXPECT_EQ(run("Name \"b.txt\", \"B.txt\" : Dim f() As String : Glob \"b.*\", f() : Print f(0)"), "B.txt\n");
}

TEST_F(ScriptFileLibraryTests, DeletesFiles) {
    write("a.txt", "a");
    fs::create_directory(m_folder / "empty");
    EXPECT_EQ(run("Kill \"a.txt\" : Print FileExists(\"a.txt\")"), " 0\n");
    EXPECT_EQ(run("Print Kill(\"a.txt\"); Kill(\"empty\")"), " 2 2\n");
    EXPECT_EQ(run("Kill \"a.txt\""), "error 1: Can't delete 'a.txt': no such file or folder\n");
    EXPECT_EQ(run("Kill \"empty\""), "error 1: Can't delete 'empty': it is a folder\n");
    EXPECT_TRUE(exists("empty"));
}

// ---------------------------------------------------------------------------
// Folders
// ---------------------------------------------------------------------------

TEST_F(ScriptFileLibraryTests, MakesFolders) {
    write("a.txt", "a");
    EXPECT_EQ(run("MakeFolders \"dist/img/icons\" : MakeFolders \"dist/img/icons/\" : Print FolderExists(\"dist/img/icons\"); FolderExists(\"dist/\"); FolderExists(\"a.txt\")"), "-1-1 0\n");
    EXPECT_EQ(run("MkDir \"one\" : MkDir \"one/two/\" : Print FolderExists(\"one/two\"); MkDir(\"one\"); MkDir(\"x/y\"); MkDir(\"a.txt\"); MakeFolders(\"a.txt\"); MakeFolders(\"a.txt/b\")"), "-1-1-1-1 1 1\n");
    EXPECT_EQ(run("MkDir \"one\""), "error 1: Can't create the folder 'one': it already exists\n");
    EXPECT_EQ(run("Print RmDir(\"one\"); RmDir(\"a.txt\"); RmDir(\"no\")\nRmDir \"one/two\" : RmDir \"one/\" : Print FolderExists(\"one\")"), "-1-1-1\n 0\n");
}

TEST_F(ScriptFileLibraryTests, DeletesFolders) {
    write("dist/a/b.txt", "b");
    write("file.txt", "x");
    EXPECT_EQ(run("DeleteFolder \"dist/\" : DeleteFolder \"dist\" : Print FolderExists(\"dist\")"), " 0\n");
    EXPECT_EQ(run("DeleteFolder \"file.txt\""), "error 1: Can't delete the folder 'file.txt': it isn't a folder\n");
    EXPECT_TRUE(exists("file.txt"));
}

TEST_F(ScriptFileLibraryTests, KeepsTheCurrentFolder) {
    // `..` is still inside the test's folder.
    write("sub/inner/a.txt", "a");
    for (const auto* folder : { ".", ".." }) {
        EXPECT_EQ(run("ChDir \"sub/inner\" : Print DeleteFolder(\"" + std::string { folder } + "\")"), " 1\n") << folder;
        EXPECT_TRUE(exists("sub/inner/a.txt")) << folder;
    }
    EXPECT_EQ(run("ChDir \"sub\" : DeleteFolder \".\""), "error 1: Can't delete the folder '.': " + fromPath(m_folder / "sub") + " is needed\n");
}

TEST_F(ScriptFileLibraryTests, DeletesLinksAndNotTheirTargets) {
    write("elsewhere/keep.txt", "keep");
    write("dist/a.txt", "a");
    if (!link("dist/link", "elsewhere")) {
        GTEST_SKIP() << "The system doesn't allow links";
    }
    EXPECT_EQ(run("DeleteFolder \"dist\""), "");
    EXPECT_FALSE(exists("dist"));
    EXPECT_EQ(read("elsewhere/keep.txt"), "keep");
}

// ---------------------------------------------------------------------------
// Glob
// ---------------------------------------------------------------------------

TEST_F(ScriptFileLibraryTests, FindsFiles) {
    for (const auto* name : { "assets/b.png", "assets/img/a.PNG", "assets/.cache/c.png", "assets/.d.png", "assets/img/deep/e.png", "assets/f.txt", "z.png" }) {
        write(name, "");
    }
    fs::create_directory(m_folder / "assets" / "folder.png");
    const auto files = [&](const std::string& pattern) { return run("Dim f() As String : Glob \"" + pattern + "\", f() : Print Join(f(), \" \")"); };
    EXPECT_EQ(files("assets/**/*.png"), "assets/b.png assets/img/a.PNG assets/img/deep/e.png\n");
    EXPECT_EQ(files("assets/*.png"), "assets/b.png\n");
    EXPECT_EQ(files("assets/.*.png"), "assets/.d.png\n");
    EXPECT_EQ(files("assets/.cache/*"), "assets/.cache/c.png\n");
    EXPECT_EQ(files("**/?.png"), "assets/b.png assets/img/a.PNG assets/img/deep/e.png z.png\n");
    EXPECT_EQ(files("**/**/deep/**/*"), "assets/img/deep/e.png\n");
    EXPECT_EQ(files("assets/img/**"), "assets/img/a.PNG assets/img/deep/e.png\n");
    EXPECT_EQ(files("*/*/*.png"), "assets/img/a.PNG\n");
    EXPECT_EQ(files("assets/f.txt"), "assets/f.txt\n");
    EXPECT_EQ(files("assets"), "\n");
    EXPECT_EQ(files("nothing/*.png"), "\n");
    EXPECT_EQ(files(""), "\n");
    EXPECT_EQ(files("assets/img/../f.*"), "assets/img/../f.txt\n");
    EXPECT_EQ(files("./z.*"), "./z.png\n");
    EXPECT_EQ(files(fromPath(m_folder) + "/z.*"), fromPath(m_folder) + "/z.png\n");
    EXPECT_EQ(run("Dim f() As String : ChDir \"assets\" : Glob \"../*.png\", f() : Print Join(f(), \" \"); Glob(\"x*\", f()); UBound(f)"), "../z.png 0-1\n");
}

#ifdef _WIN32
/// Windows allows names that aren't valid Unicode, which scripts can't have.
TEST_F(ScriptFileLibraryTests, SkipsNamesThatAreNotUnicode) {
    write("b.txt", "");
    write("c.txt", "");
    std::ofstream { m_folder / L"a\xD800.txt" } << "";
    EXPECT_EQ(std::ranges::distance(std::filesystem::directory_iterator { m_folder }), 3);
    EXPECT_EQ(run("Print Dir(\"*.txt\"); Dir(); Dir(); \".\""), "b.txtc.txt.\n");
    EXPECT_EQ(run("Dim files() As String\nPrint Glob(\"*.txt\", files()); files(0)"), " 2b.txt\n");
}
#endif

TEST_F(ScriptFileLibraryTests, GlobDoesNotFollowLinksForAnyFolder) {
    write("a/b/c.txt", "");
    if (!link("a/b/up", "a")) {
        GTEST_SKIP() << "The system doesn't allow links";
    }
    EXPECT_EQ(run("Dim f() As String : Glob \"**/*.txt\", f() : Print Join(f(), \" \")"), "a/b/c.txt\n");
    EXPECT_EQ(run("Dim f() As String : Glob \"a/b/up/b/*.txt\", f() : Print Join(f(), \" \")"), "a/b/up/b/c.txt\n");
}

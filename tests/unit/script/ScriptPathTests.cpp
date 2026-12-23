//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ScriptTestSupport.hpp"
#include "script/Paths.hpp"
#include "script/library/FolderGuard.hpp"
#include "script/library/Glob.hpp"

namespace fs = std::filesystem;
using namespace fbide::script;
using namespace fbide::script::test;

/// Tests that only look at paths and names. They change no files.

TEST(ScriptPathTests, PartsOfPaths) {
    EXPECT_EQ(run(R"(Print FileName("a/b.tar.gz"); "|"; FileStem("a/b.tar.gz"); "|"; FileExt("a/b.tar.gz"); "|"; FolderName("a/b.tar.gz"))"), "b.tar.gz|b.tar|.gz|a\n");
    EXPECT_EQ(run(R"(Print FileName("a/"); "|"; FileExt(".gitignore"); "|"; FileStem(".gitignore"); "|"; FolderName("a"); "|"; FolderName("/a"); "|"; FileName(""))"), "||.gitignore||/|\n");
    EXPECT_EQ(run(R"(Print PathJoin("a", "b"); "|"; PathJoin("a/", "b", "c.txt"); "|"; PathJoin("", "b"); "|"; PathJoin("a", ""); "|"; PathJoin("a", "b", "c", "d"); "|"; PathJoin("a", "/b"))"), "a/b|a/b/c.txt|b|a|a/b/c/d|/b\n");
    EXPECT_EQ(run("Print FileName(\"a/\xE6\x97\xA5\xE6\x9C\xAC.png\")"), "\xE6\x97\xA5\xE6\x9C\xAC.png\n");
#ifdef _WIN32
    EXPECT_EQ(run(R"(Print FileName("C:\a\b.txt"); "|"; FolderName("C:\a\b.txt"); "|"; FolderName("\\server\share\a\b.txt"); "|"; PathJoin("C:\a", "b"))"), "b.txt|C:/a|//server/share/a|C:/a/b\n");
#endif
}

TEST(ScriptPathTests, ResolvesPaths) {
#ifdef _WIN32
    const Call call { "C:\\work\\project", {}, nullptr };
    EXPECT_EQ(call.resolve("a/b.txt"), fs::path { "C:\\work\\project\\a\\b.txt" });
    EXPECT_EQ(call.resolve("../b.txt"), fs::path { "C:\\work\\b.txt" });
    EXPECT_EQ(call.resolve("/b.txt"), fs::path { "C:\\b.txt" });
    EXPECT_EQ(call.resolve("D:/b.txt"), fs::path { "D:\\b.txt" });
    EXPECT_EQ(call.resolve("D:b.txt"), fs::path { "D:\\b.txt" });
    EXPECT_EQ(call.resolve("//server/share/b.txt"), fs::path { "\\\\server\\share\\b.txt" });
#else
    const Call call { "/work/project", {}, nullptr };
    EXPECT_EQ(call.resolve("a/b.txt"), fs::path { "/work/project/a/b.txt" });
    EXPECT_EQ(call.resolve("../b.txt"), fs::path { "/work/b.txt" });
    EXPECT_EQ(call.resolve("/b.txt"), fs::path { "/b.txt" });
#endif
    EXPECT_THROW(std::ignore = call.resolve(std::string_view { "a\0b", 3 }), std::invalid_argument);
}

TEST(ScriptPathTests, MatchesNames) {
    EXPECT_TRUE(matchesName("*.png", "a.PNG"));
    EXPECT_TRUE(matchesName("*", ""));
    EXPECT_TRUE(matchesName("a*b*c", "aXbXbXc"));
    EXPECT_FALSE(matchesName("a*b*c", "aXbXbX"));
    EXPECT_TRUE(matchesName("?.txt", "\xC3\xB5.txt"));
    EXPECT_FALSE(matchesName("?.txt", "ab.txt"));
    EXPECT_FALSE(matchesName("a?", "a"));
    EXPECT_FALSE(matchesName("", "a"));
    EXPECT_TRUE(matchesName("*\xC3\xB5", "a\xC3\xB5"));
    EXPECT_FALSE(matchesName(std::string(50, '*') + "b", std::string(5000, 'a')));
}

/// `whyKeepFolder` only answers. Roots and the home folder are tested here and
/// never by running `DeleteFolder` on them.
TEST(ScriptPathTests, GuardKeepsRootsAndNeededFolders) {
    const auto temp = fs::canonical(fs::temp_directory_path());
    const std::vector needed { temp };
    EXPECT_TRUE(whyKeepFolder(temp.root_path(), {}).has_value());
    for (auto folder = temp; folder != folder.parent_path(); folder = folder.parent_path()) {
        EXPECT_TRUE(whyKeepFolder(folder, needed).has_value()) << folder;
    }
    EXPECT_FALSE(whyKeepFolder(temp / "fbide-not-there", needed).has_value());
#ifdef _WIN32
    EXPECT_TRUE(whyKeepFolder("\\\\server\\share", {}).has_value());
    EXPECT_TRUE(whyKeepFolder("\\\\server\\share\\", {}).has_value());
    auto otherCase = temp.native();
    std::ranges::transform(otherCase, otherCase.begin(), [](const wchar_t ch) { return ch >= L'a' && ch <= L'z' ? static_cast<wchar_t>(ch - L'a' + L'A') : ch; });
    EXPECT_TRUE(whyKeepFolder(otherCase, needed).has_value());
#endif
}

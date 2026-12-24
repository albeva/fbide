//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <wx/wfstream.h>
#include <wx/zipstrm.h>
#include "ScriptFolderTest.hpp"
#include "script/ArchiveLibrary.hpp"
#include "utils/PathConversions.hpp"

using namespace fbide::script;
using namespace fbide::script::test;
namespace fs = std::filesystem;

class ScriptArchiveTests : public ScriptFolderTest {
protected:
    [[nodiscard]] auto run(const std::string_view source) const -> std::string {
        return runScript(source, makeEnvironment(&fbide::addArchiveLibrary), { .folder = m_folder }).output;
    }

    /// Names in an archive, each with its content.
    [[nodiscard]] auto contentsOf(const std::string_view name) const -> std::map<std::string, std::string> {
        std::map<std::string, std::string> contents;
        wxFFileInputStream file { fbide::toWxString(m_folder / toPath(name)) };
        wxZipInputStream zip { file };
        while (const auto entry = std::unique_ptr<wxZipEntry> { zip.GetNextEntry() }) {
            std::string text(static_cast<std::size_t>(entry->GetSize()), '\0');
            zip.Read(text.data(), text.size());
            contents[entry->GetInternalName().utf8_string() + (entry->IsDir() ? "/" : "")] = text;
        }
        return contents;
    }

    /// An archive with files of any name.
    void makeArchive(const std::string_view name, const std::initializer_list<const char*> files) const {
        wxFFileOutputStream file { fbide::toWxString(m_folder / toPath(name)) };
        wxZipOutputStream zip { file };
        for (const auto* const entry : files) {
            auto item = std::make_unique<wxZipEntry>();
            item->SetName(wxString::FromUTF8(entry), wxPATH_UNIX);
            ASSERT_TRUE(zip.PutNextEntry(item.release()));
            ASSERT_TRUE(zip.WriteAll("evil", 4));
        }
        ASSERT_TRUE(zip.Close());
    }

    /// Number of files and folders in the folder of the test.
    [[nodiscard]] auto count() const -> std::ptrdiff_t {
        return std::distance(fs::recursive_directory_iterator { m_folder }, fs::recursive_directory_iterator {});
    }
};

using Contents = std::map<std::string, std::string>;

TEST_F(ScriptArchiveTests, Folder) {
    write("dist/readme.txt", "read me");
    write("dist/data/a.png", std::string(200000, 'a'));
    fs::create_directory(m_folder / "dist" / "empty");
    EXPECT_EQ(run("Zip(\"dist\", \"game.zip\")\nPrint Zip(\"dist/\", \"other.zip\"); Err"), " 0 0\n");
    EXPECT_EQ(contentsOf("game.zip"), (Contents { { "readme.txt", "read me" }, { "data/a.png", std::string(200000, 'a') }, { "empty/", "" } }));
    EXPECT_EQ(contentsOf("other.zip"), contentsOf("game.zip"));
    EXPECT_LT(fs::file_size(m_folder / "game.zip"), 10000); // Compressed.
}

TEST_F(ScriptArchiveTests, Files) {
    write("src/main.bas", "Print 1");
    write("src/sub/b.bas", "Print 2");
    write("notes.txt", "notes");
    EXPECT_EQ(run("Dim files() As String\nGlob(\"src/**/*.bas\", files())\nArrayAdd(files(), \"./notes.txt\")\nZip(files(), \"src.zip\")"), "");
    EXPECT_EQ(contentsOf("src.zip"), (Contents { { "src/main.bas", "Print 1" }, { "src/sub/b.bas", "Print 2" }, { "notes.txt", "notes" } }));
    EXPECT_EQ(run("Zip(\"src/main.bas\", \"one.zip\")"), "");
    EXPECT_EQ(contentsOf("one.zip"), (Contents { { "main.bas", "Print 1" } }));
}

TEST_F(ScriptArchiveTests, ArchiveInItsOwnFolder) {
    write("a.txt", "a");
    EXPECT_EQ(run("Zip(\".\", \"all.zip\")\nZip(\".\", \"all.zip\")"), "");
    EXPECT_EQ(contentsOf("all.zip"), (Contents { { "a.txt", "a" } }));
    EXPECT_EQ(run("Dim files() As String\nGlob(\"*\", files())\nZip(files(), \"all.zip\")\nPrint ArrayLen(files())"), " 2\n");
    EXPECT_EQ(contentsOf("all.zip"), (Contents { { "a.txt", "a" } }));
    EXPECT_EQ(run("Zip(\"all.zip\", \"all.zip\")"), "error 1: Can't make the archive 'all.zip': it can't contain itself\n");
    EXPECT_EQ(contentsOf("all.zip"), (Contents { { "a.txt", "a" } }));
}

TEST_F(ScriptArchiveTests, ThereAndBack) {
    const std::string name = "\xC3\xA4\xE6\x97\xA5.txt"; // Not in ASCII.
    write("dist/" + name, "text");
    write("dist/data/zero.bin", std::string(3, '\0'));
    write("dist/none.txt", "");
    const auto time = fs::last_write_time(m_folder / "dist" / "none.txt") - std::chrono::hours { 1000 };
    fs::last_write_time(m_folder / "dist" / "none.txt", time);
    EXPECT_EQ(run("Zip(\"dist\", \"a.zip\")\nUnzip(\"a.zip\", \"out/new\")"), "");
    EXPECT_EQ(read("out/new/" + name), "text");
    EXPECT_EQ(read("out/new/data/zero.bin"), std::string(3, '\0'));
    EXPECT_EQ(read("out/new/none.txt"), "");
    // Archives have a time every two seconds.
    EXPECT_LE(std::chrono::abs(fs::last_write_time(m_folder / "out" / "new" / "none.txt") - time), std::chrono::seconds { 2 });
    // Files that are there are replaced.
    write("out/new/" + name, "other");
    EXPECT_EQ(run("Unzip(\"a.zip\", \"out/new\")"), "");
    EXPECT_EQ(read("out/new/" + name), "text");
}

#ifndef __WXMSW__
TEST_F(ScriptArchiveTests, ProgramsStayPrograms) {
    write("dist/run.sh", "#!/bin/sh");
    fs::permissions(m_folder / "dist" / "run.sh", fs::perms::owner_all);
    EXPECT_EQ(run("Zip(\"dist\", \"a.zip\")\nUnzip(\"a.zip\", \"out\")"), "");
    EXPECT_EQ(fs::status(m_folder / "out" / "run.sh").permissions(), fs::perms::owner_all);
}
#endif

TEST_F(ScriptArchiveTests, LinksToFolders) {
    write("dist/a.txt", "a");
    if (!link("dist/up", ".")) {
        GTEST_SKIP() << "The system doesn't allow links";
    }
    EXPECT_EQ(run("Zip(\"dist\", \"a.zip\")"), "");
    EXPECT_EQ(contentsOf("a.zip"), (Contents { { "a.txt", "a" } }));
}

TEST_F(ScriptArchiveTests, ArchivesThatPointOutside) {
    fs::create_directory(m_folder / "in");
    int number = 0;
    for (const auto* const name : { "../a.txt", "x/../../a.txt", ".. /a.txt", "x/..." }) {
        const auto archive = std::to_string(++number) + ".zip";
        makeArchive(archive, { "good.txt", name });
        const auto before = count();
        const auto output = run("Unzip(\"" + archive + "\", \"in\")");
        EXPECT_TRUE(output.starts_with("error 1: Can't unpack '" + archive + "' to 'in': '")) << output;
        EXPECT_TRUE(output.ends_with("isn't a path inside of the folder\n")) << output;
        EXPECT_EQ(count(), before) << name; // Not even the good one.
    }
#ifdef __WXMSW__
    makeArchive("windows.zip", { "..\\a.txt" });
    EXPECT_TRUE(run("Unzip(\"windows.zip\", \"in\")").ends_with("isn't a path inside of the folder\n"));
    makeArchive("drive.zip", { "C:a.txt" });
    EXPECT_TRUE(run("Unzip(\"drive.zip\", \"in\")").ends_with("isn't a path inside of the folder\n"));
#endif
}

TEST_F(ScriptArchiveTests, Failures) {
    write("a.txt", "a");
    write("old.zip", "old");
    EXPECT_EQ(run("Zip(\"none\", \"old.zip\")"), "error 1: Can't make the archive 'old.zip': there is no 'none'\n");
    EXPECT_EQ(read("old.zip"), "old");
    EXPECT_TRUE(run("Zip(\"a.txt\", \"none/new.zip\")").starts_with("error 1: Can't make the archive 'none/new.zip': "));
    for (const auto* const file : { "../a.txt", "/a.txt", "" }) {
        EXPECT_EQ(run("Dim files(...) As String = {\"" + std::string { file } + "\"}\nZip(files(), \"new.zip\")"), "error 2: Can't make the archive 'new.zip': '" + std::string { file } + "' needs a path inside of the current folder\n");
    }
    // It is deleted when it couldn't be finished.
    EXPECT_EQ(run("Dim files(...) As String = {\"a.txt\", \"none\"}\nPrint Zip(files(), \"new.zip\"); FileExists(\"new.zip\")\nPrint ErrorMessage()"), " 1 0\nCan't make the archive 'new.zip': 'none': there is no such file\n");
    EXPECT_FALSE(exists("new.zip"));

    EXPECT_EQ(run("Unzip(\"a.txt\", \"out\")"), "error 1: Can't unpack 'a.txt' to 'out': it isn't a zip archive, or it is broken\n");
    EXPECT_TRUE(run("Unzip(\"none.zip\", \"out\")").starts_with("error 1: Can't unpack 'none.zip' to 'out': "));
    EXPECT_FALSE(exists("out"));
}

TEST_F(ScriptArchiveTests, BrokenArchive) {
    std::string text;
    for (int number = 0; number < 5000; number++) {
        text += std::to_string(number * number % 7919);
    }
    write("a.txt", text);
    EXPECT_EQ(run("Zip(\"a.txt\", \"a.zip\")"), "");
    auto bytes = read("a.zip");
    bytes[bytes.size() / 2] = static_cast<char>(bytes[bytes.size() / 2] ^ 0x55);
    write("a.zip", bytes);
    const auto output = run("Unzip(\"a.zip\", \"out\")");
    EXPECT_EQ(output, "error 1: Can't unpack 'a.zip' to 'out': 'a.txt': it can't be read\n");
    EXPECT_FALSE(exists("out/a.txt"));
    // The end is missing, as after a download that has stopped.
    bytes.resize(bytes.size() / 2);
    write("a.zip", bytes);
    EXPECT_TRUE(run("Unzip(\"a.zip\", \"out\")").starts_with("error 1: Can't unpack 'a.zip'"));
    EXPECT_FALSE(exists("out/a.txt"));
}

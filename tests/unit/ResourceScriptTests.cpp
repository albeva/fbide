//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <gtest/gtest.h>
#include "compiler/BuildReport.hpp"
#include "compiler/ResourceScript.hpp"
#include "utils/PathConversions.hpp"

using namespace fbide;
namespace fs = std::filesystem;

class ResourceScriptTests : public testing::Test {
protected:
    void SetUp() override {
        const auto name = wxFileName::CreateTempFileName("fbide_rc_test");
        wxRemoveFile(name);
        m_root = fs::canonical(toFsPath(name).parent_path()) / toFsPath(name).filename();
        for (const auto* file : { "app.ico", "my icon.ico", "src/near.bmp", "res/app.manifest", "gone/x.txt" }) {
            write(file, "x");
        }
    }
    void TearDown() override {
        std::error_code ec;
        fs::remove_all(m_root, ec);
    }

    void write(const std::string& path, const std::string_view text) const {
        const auto file = at(path);
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << text;
    }
    [[nodiscard]] auto at(const std::string& path) const -> fs::path { return m_root / toFsPath(wxString::FromUTF8(path)); }

    /// The files that src/app.rc with this text uses, relative to the root.
    [[nodiscard]] auto find(const std::string_view text) const -> std::vector<std::string> {
        write("src/app.rc", text);
        std::vector<std::string> names;
        for (const auto& file : findResourceFiles(at("src/app.rc"), m_root)) {
            names.push_back(toWxString(file.lexically_relative(m_root).generic_wstring()).utf8_string());
        }
        return names;
    }

    using Names = std::vector<std::string>;
    fs::path m_root;
};

TEST_F(ResourceScriptTests, NamesInAnyForm) {
    EXPECT_EQ(find("A ICON app.ico\r\nB ICON \"my icon.ico\"\r\nC BITMAP near.bmp\r\n"), (Names { "app.ico", "my icon.ico", "src/near.bmp" }));
    EXPECT_EQ(find("1 24 \"res\\\\app.manifest\"\n"), Names { "res/app.manifest" });
    EXPECT_EQ(find("1 24 res/app.manifest"), Names { "res/app.manifest" });
    EXPECT_EQ(find("A ICON app.ico\nB ICON APP.ICO\nC ICON app.ico").size(), 1U);
    EXPECT_EQ(find("1 RCDATA { 1, 2, \"x\" }\n// res gone\n\"\n\"app.ico"), Names { "app.ico" });
    EXPECT_EQ(find(""), Names {});
    write("12", "x"); // a number isn't looked for
    write("12.ico", "x");
    EXPECT_EQ(find("12 ICON 12.ico"), Names { "12.ico" });
    EXPECT_EQ(find("1 ICON \"12\""), Names { "12" });
}

TEST_F(ResourceScriptTests, IncludedText) {
    write("res/more.rc2", "#include \"deep.h\"\n#include \"more.rc2\"\n");
    write("res/deep.h", "D ICON app.ico\n");
    write("data.txt", "\"gone/x.txt\"");
    EXPECT_EQ(find("#include <windows.h>\n#include \"res/more.rc2\"\nX RCDATA data.txt\n"),
        (Names { "res/more.rc2", "res/deep.h", "app.ico", "data.txt" }));
    // Named before, but not as an include
    EXPECT_EQ(find("X RCDATA data.txt\n# include \"data.txt\"\n"), Names { "data.txt" });
}

TEST_F(ResourceScriptTests, Encodings) {
    write("grün.ico", "x");
    const auto text = wxString::FromUTF8("A ICON \"grün.ico\"\r\n");
    EXPECT_EQ(find(text.utf8_string()), Names { "grün.ico" });
    EXPECT_EQ(find("\xEF\xBB\xBF" + text.utf8_string()), Names { "grün.ico" });
    write("more.rc2", "A ICON app.ico");
    EXPECT_EQ(find("\xEF\xBB\xBF#include \"more.rc2\"\r\n"), (Names { "more.rc2", "app.ico" }));
    const auto wide = text.mb_str(wxMBConvUTF16LE());
    EXPECT_EQ(find("\xFF\xFE" + std::string(wide.data(), wide.length())), Names { "grün.ico" });
    EXPECT_EQ(find("A ICON \"gr\xFCn.ico\"\r\n"), Names { "grün.ico" });
}

TEST_F(ResourceScriptTests, NoNamesOfOtherComputers) {
    EXPECT_EQ(find("//app.ico\nA ICON \"\\\\\\\\server\\\\share\\\\a.ico\"\n/"), Names {});
}

TEST_F(ResourceScriptTests, MessagesOfGoRC) {
    write("src/bad (2).rc", "x");
    write("src/more.rc2", "x");
    wxArrayString lines;
    for (const auto* line : { "", "Error!", "Line 3 of Resource Script (src/bad (2).rc):-", "Could not find file:-", "gone.ico", "", "OBJ file not made",
             "Error!", "Line 12 of the include file src/more.rc2:-", "Unknown word", "", "Error!", "Could not open source file (src/x.RC)", "",
             "main.bas(3) error 4: text", "Error!" }) {
        lines.Add(line);
    }
    const auto messages = readMessages(lines, m_root);
    ASSERT_EQ(messages.size(), 6U);
    EXPECT_EQ(messages[0].file, at("src/bad (2).rc"));
    EXPECT_EQ(messages[0].line, 3);
    EXPECT_EQ(messages[0].severity, FbcSeverity::Error);
    EXPECT_EQ(messages[0].text, "Could not find file: gone.ico");
    EXPECT_EQ(messages[1].text, "OBJ file not made");
    EXPECT_EQ(messages[1].severity, FbcSeverity::None);
    EXPECT_EQ(messages[2].file, at("src/more.rc2"));
    EXPECT_EQ(messages[2].line, 12);
    EXPECT_EQ(messages[2].text, "Unknown word");
    EXPECT_EQ(messages[3].line, -1);
    EXPECT_EQ(messages[3].text, "Could not open source file (src/x.RC)");
    EXPECT_EQ(messages[3].severity, FbcSeverity::Error);
    EXPECT_EQ(messages[4].text, "main.bas(3) error 4: text"); // there is no such file
}

TEST_F(ResourceScriptTests, MessagesOfWindres) {
    write("src/app.rc", "x");
    wxArrayString lines;
    lines.Add("/usr/bin/x86_64-w64-mingw32-windres: src/app.rc:7: syntax error");
    lines.Add("src/app.rc:8: no icon");
    lines.Add("src/app.rc: no line");
    const auto messages = readMessages(lines, m_root);
    ASSERT_EQ(messages.size(), 3U);
    EXPECT_EQ(messages[0].file, at("src/app.rc"));
    EXPECT_EQ(messages[0].line, 7);
    EXPECT_EQ(messages[0].text, "syntax error");
    EXPECT_EQ(messages[1].line, 8);
    EXPECT_EQ(messages[2].line, -1);
}

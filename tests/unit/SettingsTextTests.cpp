//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <gtest/gtest.h>
#include "workspace/settings/SettingsText.hpp"

using namespace fbide;

TEST(SettingsTextTests, ListsHaveAnItemPerLine) {
    const std::vector<wxString> items { "APP=12", "TITLE=\"My app\"", "C:\\x" };
    EXPECT_EQ(joinLines(items), "APP=12\nTITLE=\"My app\"\nC:\\x");
    EXPECT_EQ(splitLines(joinLines(items)), items);
    EXPECT_EQ(splitLines("\n  a b \r\n\n\tc\n"), (std::vector<wxString> { "a b", "c" }));
    EXPECT_TRUE(splitLines("").empty());
    EXPECT_EQ(joinLines({}), "");
}

TEST(SettingsTextTests, FoldersAreCleaned) {
    EXPECT_EQ(cleanFolder(" \"third party/inc\" "), "third party/inc");
    EXPECT_EQ(cleanFolder("lib/<$target>"), "lib/<$target>");
    EXPECT_EQ(cleanFolder("\""), "\"");
    EXPECT_EQ(cleanFolder(""), "");
#ifdef __WXMSW__
    EXPECT_EQ(cleanFolder("..\\lib\\\u00FC"), "../lib/\u00FC");
#endif
}

TEST(SettingsTextTests, PickedFoldersAreRelativeToTheProject) {
#ifdef __WXMSW__
    EXPECT_EQ(relativeFolder(L"C:\\dev\\snake", L"C:\\dev\\snake\\third party\\inc"), "third party/inc");
    EXPECT_EQ(relativeFolder(L"C:\\dev\\snake", L"c:\\Dev\\engine"), "../engine");
    EXPECT_EQ(relativeFolder(L"C:\\dev\\snake", L"C:\\dev\\snake"), ".");
    EXPECT_EQ(relativeFolder(L"C:\\dev\\snake", L"D:\\libs\\inc"), "D:/libs/inc");
    EXPECT_EQ(relativeFolder(L"C:\\dev\\snake", L"D:\\"), "D:/");
    EXPECT_EQ(relativeFolder(L"C:\\dev\\snake", L"\\\\server\\share\\inc"), "//server/share/inc");
#else
    EXPECT_EQ(relativeFolder("/dev/snake", "/dev/snake/third party/inc"), "third party/inc");
    EXPECT_EQ(relativeFolder("/dev/snake", "/dev/engine"), "../engine");
    EXPECT_EQ(relativeFolder("/dev/snake", "/dev/snake"), ".");
#endif
}

TEST(SettingsTextTests, PickedFilesAreRelativeToTheProject) {
#ifdef __WXMSW__
    EXPECT_EQ(relativeFile(L"C:\\dev\\snake", L"c:\\Dev\\my engine\\\u00FC.fbp"), L"../my engine/\u00FC.fbp");
    EXPECT_EQ(relativeFile(L"C:\\dev\\snake", L"C:\\dev\\snake\\engine.fbp"), "engine.fbp");
    EXPECT_EQ(relativeFile(L"C:\\dev\\snake", L"D:\\libs\\engine.fbp"), "D:/libs/engine.fbp");
#else
    EXPECT_EQ(relativeFile("/dev/snake", "/dev/my engine/engine.fbp"), "../my engine/engine.fbp");
    EXPECT_EQ(relativeFile("/dev/snake", "/dev/snake/engine.fbp"), "engine.fbp");
#endif
}

TEST(SettingsTextTests, NameOfATargetMustBeAFileName) {
    EXPECT_TRUE(isValidFileName("Win32 GUI (copy)"));
    for (const auto* name : { "", "<$target>", "a/b", "a ", "a." }) {
        EXPECT_FALSE(isValidFileName(name)) << name;
    }
}

TEST(SettingsTextTests, OutputNameMustBeAFileName) {
    for (const auto* name : { "", "snake", "my snake", "snake.1", "<$name>-<$target>.<$system>", "\u65E5\u672C" }) {
        EXPECT_TRUE(isValidOutputName(wxString::FromUTF8(name))) << name;
    }
    for (const auto* name : { "bin/snake", "bin\\snake", "a:b", "what?", "a*", "\"a\"", "<name>", "a|b", ".", "..", "snake.", "a\tb" }) {
        EXPECT_FALSE(isValidOutputName(name)) << name;
    }
}

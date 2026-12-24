//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <gtest/gtest.h>
#include "workspace/BuildSettings.hpp"
#include "workspace/settings/SettingsText.hpp"

using namespace fbide;

namespace {
auto indexOf(const wxString& flag) -> std::size_t {
    for (std::size_t index = 0; index < kKnownFlags.size(); index++) {
        if (flag == kKnownFlags.at(index).flag) {
            return index;
        }
    }
    throw std::out_of_range(flag.utf8_string());
}

/// The ticked flags, in the order of the table.
auto ticked(const FlagView& view) -> wxString {
    wxString result;
    for (std::size_t index = 0; index < kKnownFlags.size(); index++) {
        if (view.ticked.at(index)) {
            result += (result.empty() ? "" : ", ") + wxString(kKnownFlags.at(index).flag);
        }
    }
    return result;
}

/// `flags` after ticking or unticking one of them in the dialog.
auto withTick(const wxString& flags, const wxString& flag, const bool on) -> wxString {
    auto view = splitFlags(flags);
    view.tick(indexOf(flag), on);
    return joinFlags(flags, view);
}

/// `flags` after typing `others` in the dialog.
auto withOthers(const wxString& flags, const wxString& others) -> wxString {
    auto view = splitFlags(flags);
    view.setOthers(others);
    return joinFlags(flags, view);
}
} // namespace

// --- flags --------------------------------------------------------------------

TEST(SettingsTextTests, FlagsAreSplitIntoTicksAndOthers) {
    const auto view = splitFlags("-vec 2 -gen  gcc -mt -include \"my file.bi\" -O 2 -O 0 -fancy");
    EXPECT_EQ(ticked(view), "-O 2, -gen gcc, -mt");
    EXPECT_EQ(view.others, "-vec 2 -include \"my file.bi\" -O 0 -fancy");
    EXPECT_EQ(splitFlags(""), FlagView {});
}

TEST(SettingsTextTests, ValueOfAnOptionIsNoFlag) {
    for (const auto* flags : { "-Wc -g", "-Wl -strip,-g", "-map -e", "-entry -mt", "-w", "-gen", "\"-O 2\"" }) {
        EXPECT_EQ(ticked(splitFlags(flags)), "") << flags;
        EXPECT_EQ(splitFlags(flags).others, flags);
    }
    // Case counts for fbc.
    EXPECT_EQ(splitFlags("-o 2 -G -r").others, "-o 2 -G -r");
}

TEST(SettingsTextTests, UntouchedFlagsStayAsTheyAreWritten) {
    for (const auto* flags : { "", "-exx   -g", "-g -g", "-e -exx -O 1 -O 2", "-d \"X=1\" -mt", "-d \"T=\"\"a b\"\"\"", " -g " }) {
        EXPECT_EQ(joinFlags(flags, splitFlags(flags)), flags);
    }
    // Neither when the user changes something and takes it back.
    auto view = splitFlags("-g  -vec 2 -exx");
    view.tick(indexOf("-g"), false);
    view.tick(indexOf("-e"), true);
    view.tick(indexOf("-exx"), true);
    view.tick(indexOf("-g"), true);
    EXPECT_EQ(joinFlags("-g  -vec 2 -exx", view), "-g  -vec 2 -exx");
}

TEST(SettingsTextTests, TickingChangesOnlyThatFlag) {
    const wxString flags = "-g -vec 2 -exx -include \"a b.bi\"";
    EXPECT_EQ(withTick(flags, "-mt", true), "-g -vec 2 -exx -include \"a b.bi\" -mt");
    EXPECT_EQ(withTick(flags, "-g", false), "-vec 2 -exx -include \"a b.bi\"");
    EXPECT_EQ(withTick("-g -mt -g", "-g", false), "-mt");
    EXPECT_EQ(withTick("-O 2", "-O 2", false), "");
}

TEST(SettingsTextTests, FlagsOfAGroupExcludeEachOther) {
    EXPECT_EQ(withTick("-g -exx -mt", "-e", true), "-g -mt -e");
    EXPECT_EQ(withTick("-O 1 -g", "-O 3", true), "-g -O 3");
    EXPECT_EQ(withTick("-gen gas", "-gen gcc", true), "-gen gcc");
    EXPECT_EQ(withTick("-w all", "-w none", true), "-w none");
    EXPECT_EQ(withTick("-lang qb", "-lang fblite", true), "-lang fblite");
    EXPECT_EQ(withTick("-e -exx", "-exx", false), "-e"); // unticking has no effect on others
    EXPECT_EQ(withTick("-w all", "-w error", true), "-w all -w error");
}

TEST(SettingsTextTests, OtherOptionsAreReplacedInTheirPlace) {
    EXPECT_EQ(withOthers("-g -vec 2 -mt", "-vec 4 -static"), "-g -vec 4 -static -mt");
    EXPECT_EQ(withOthers("-foo -g -bar", "-bar"), "-bar -g");
    EXPECT_EQ(withOthers("-g -vec 2", ""), "-g");
    EXPECT_EQ(withOthers("-g", "  -include  \"a b.bi\""), "-g -include \"a b.bi\"");
    EXPECT_EQ(withOthers("", "-d \"T=\"\"a b\"\"\""), "-d \"T=\"\"a b\"\"\"");
}

TEST(SettingsTextTests, KnownFlagsAmongTheOthersAreTicked) {
    auto view = splitFlags("-exx -vec 2");
    view.setOthers("-vec 2 -e -mt -Wc -g");
    EXPECT_EQ(ticked(view), "-e, -mt");
    EXPECT_EQ(view.others, "-vec 2 -Wc -g");
    EXPECT_EQ(joinFlags("-exx -vec 2", view), "-vec 2 -Wc -g -e -mt");
}

TEST(SettingsTextTests, NoCheckboxHasARefusedFlag) {
    for (const auto& known : kKnownFlags) {
        EXPECT_FALSE(findRefusedFlag(known.flag).has_value()) << known.flag;
        EXPECT_EQ(ticked(splitFlags(known.flag)), known.flag);
    }
}

// --- lists, folders and names -------------------------------------------------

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

TEST(SettingsTextTests, OutputNameMustBeAFileName) {
    for (const auto* name : { "", "snake", "my snake", "snake.1", "<$name>-<$profile>", "\u65E5\u672C" }) {
        EXPECT_TRUE(isValidOutputName(wxString::FromUTF8(name))) << name;
    }
    for (const auto* name : { "bin/snake", "bin\\snake", "a:b", "what?", "a*", "\"a\"", "<name>", "a|b", ".", "..", "snake.", "a\tb" }) {
        EXPECT_FALSE(isValidOutputName(name)) << name;
    }
}

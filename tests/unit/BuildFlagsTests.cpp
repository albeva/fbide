//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <gtest/gtest.h>
#include "config/Value.hpp"
#include "workspace/BuildFlags.hpp"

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
auto withTick(wxString flags, const wxString& flag, const bool on) -> wxString {
    changeFlag(flags, indexOf(flag), on);
    return flags;
}

/// `flags` after typing `others` in the dialog.
auto withOthers(wxString flags, const wxString& others) -> wxString {
    changeOtherFlags(flags, others);
    return flags;
}
} // namespace

// --- checkboxes and text -----------------------------------------------------

TEST(BuildFlagsTests, FlagsAreSplitIntoTicksAndOthers) {
    const auto view = splitFlags("-vec 2 -gen  gcc -mt -include \"my file.bi\" -O 2 -O 0 -fancy");
    EXPECT_EQ(ticked(view), "-O 2, -gen gcc, -mt");
    EXPECT_EQ(view.others, "-vec 2 -include \"my file.bi\" -O 0 -fancy");
    EXPECT_EQ(splitFlags(""), FlagView {});
}

TEST(BuildFlagsTests, ValueOfAnOptionIsNoFlag) {
    for (const auto* flags : { "-Wc -g", "-Wl -strip,-g", "-map -e", "-entry -mt", "-w", "-gen", "\"-O 2\"" }) {
        EXPECT_EQ(ticked(splitFlags(flags)), "") << flags;
        EXPECT_EQ(splitFlags(flags).others, flags);
    }
    // Case counts for fbc.
    EXPECT_EQ(splitFlags("-o 2 -G -r").others, "-o 2 -G -r");
}

TEST(BuildFlagsTests, UntouchedFlagsStayAsTheyAreWritten) {
    for (const auto* flags : { "", "-exx   -g", "-g -g", "-e -exx -O 1 -O 2", "-d \"X=1\" -mt", "-d \"T=\"\"a b\"\"\"", " -g " }) {
        EXPECT_EQ(joinFlags(flags, splitFlags(flags)), flags);
    }
}

TEST(BuildFlagsTests, TickingChangesOnlyThatFlag) {
    const wxString flags = "-g -vec 2 -exx -include \"a b.bi\"";
    EXPECT_EQ(withTick(flags, "-mt", true), "-g -vec 2 -exx -include \"a b.bi\" -mt");
    EXPECT_EQ(withTick(flags, "-g", false), "-vec 2 -exx -include \"a b.bi\"");
    EXPECT_EQ(withTick("-g -mt -g", "-g", false), "-mt");
    EXPECT_EQ(withTick("-O 2", "-O 2", false), "");
}

TEST(BuildFlagsTests, FlagsOfAGroupExcludeEachOther) {
    EXPECT_EQ(withTick("-g -exx -mt", "-e", true), "-g -mt -e");
    EXPECT_EQ(withTick("-O 1 -g", "-O 3", true), "-g -O 3");
    EXPECT_EQ(withTick("-gen gas", "-gen gcc", true), "-gen gcc");
    EXPECT_EQ(withTick("-w all", "-w none", true), "-w none");
    EXPECT_EQ(withTick("-lang qb", "-lang fblite", true), "-lang fblite");
    EXPECT_EQ(withTick("-e -exx", "-exx", false), "-e"); // unticking has no effect on others
    EXPECT_EQ(withTick("-w all", "-w error", true), "-w all -w error");
}

TEST(BuildFlagsTests, OtherOptionsAreReplacedInTheirPlace) {
    EXPECT_EQ(withOthers("-g -vec 2 -mt", "-vec 4 -static"), "-g -vec 4 -static -mt");
    EXPECT_EQ(withOthers("-foo -g -bar", "-bar"), "-bar -g");
    EXPECT_EQ(withOthers("-g -vec 2", ""), "-g");
    EXPECT_EQ(withOthers("-g", "  -include  \"a b.bi\""), "-g -include \"a b.bi\"");
    EXPECT_EQ(withOthers("", "-d \"T=\"\"a b\"\"\""), "-d \"T=\"\"a b\"\"\"");
}

TEST(BuildFlagsTests, OptionWithoutItsValueTakesNoOtherFlag) {
    EXPECT_EQ(withTick("-gen", "-g", true), "-g -gen");
    EXPECT_EQ(withTick("-mt -vec 2 -O", "-g", true), "-mt -g -vec 2 -O");
    EXPECT_EQ(withOthers("-vec 2 -g", "-w"), "-g -w");
}

TEST(BuildFlagsTests, KnownFlagsAmongTheOthersAreTicked) {
    EXPECT_EQ(withOthers("-exx -vec 2", "-vec 2 -e -mt -Wc -g"), "-vec 2 -Wc -g -e -mt");
}

TEST(BuildFlagsTests, NoCheckboxHasARefusedFlag) {
    for (const auto& known : kKnownFlags) {
        EXPECT_FALSE(findRefusedFlag(known.flag).has_value()) << known.flag;
        EXPECT_EQ(ticked(splitFlags(known.flag)), known.flag);
    }
}

// --- refused flags ----------------------------------------------------------

TEST(BuildFlagsTests, RefusedFlags) {
    const auto refused = [](const wxString& flags) {
        const auto found = findRefusedFlag(flags);
        return found ? found->flag + " " + found->reason : wxString {};
    };
    for (const auto* flag : { "-c", "-o", "-x", "-m", "-a", "-b", "-lib", "-dll", "-dylib" }) {
        EXPECT_EQ(refused(wxString("-g ") + flag + " value"), wxString(flag) + " setByFbide");
    }
    for (const auto* flag : { "-r", "-rr", "-pp", "-print" }) {
        EXPECT_EQ(refused(flag), wxString(flag) + " noProgram");
    }
    EXPECT_EQ(refused("-target linux"), "-target configuration");
    EXPECT_EQ(refused("\"-prefix\" x"), "-prefix configuration");
    EXPECT_EQ(refused("-g \"@my flags.txt\""), "@my flags.txt file");
    EXPECT_EQ(refused("-g ../Tools.BAS"), "../Tools.BAS source");
    EXPECT_EQ(refused("-g -gen"), "-gen noValue");

    EXPECT_EQ(refused(""), "");
    EXPECT_EQ(refused("-g -exx -mt -arch 686 -gen gcc -C -R -RR -i inc -l x"), ""); // differ in case only
    EXPECT_EQ(refused("-Wl -r -Wc -c"), "");                                        // not for fbc
    EXPECT_EQ(refused("-Wl -r -c -Wl -s"), "-c setByFbide");
    EXPECT_EQ(refused("-include all.bas -i @inc extra.o"), ""); // values, and a file to link
}

TEST(BuildFlagsTests, RefusedFlagIsDescribed) {
    Value locale;
    locale["project"]["build"]["refused"]["message"] = "No \"%s\".";
    locale["project"]["build"]["refused"]["configuration"] = "Because.";
    EXPECT_EQ(describeRefusedFlag("-g -target dos", locale), "No \"-target\". Because.");
    EXPECT_EQ(describeRefusedFlag("-g", locale), "");
}

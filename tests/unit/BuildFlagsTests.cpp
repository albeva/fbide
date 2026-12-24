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

/// What a target has for itself: flags, and the ones of Default that it turns off.
struct Own final {
    wxString flags {};
    wxString off {};

    auto operator==(const Own&) const -> bool = default;
};

void PrintTo(const Own& own, std::ostream* out) {
    *out << "{ \"" << own.flags.utf8_string() << "\", off \"" << own.off.utf8_string() << "\" }";
}

/// `own` after a click on the checkbox of `flag`, with these flags of Default.
auto clicked(const wxString& defaults, Own own, const wxString& flag) -> Own {
    const auto index = indexOf(flag);
    const bool isOn = splitFlags(combineFlags(defaults, own.flags, own.off)).ticked.at(index);
    changeFlag(defaults, own.flags, own.off, index, !isOn);
    EXPECT_NE(splitFlags(combineFlags(defaults, own.flags, own.off)).ticked.at(index), isOn) << flag;
    return own;
}

/// `flags` of Default after ticking or unticking one of them in the dialog.
auto withTick(const wxString& flags, const wxString& flag, const bool on) -> wxString {
    Own own { .flags = flags };
    changeFlag({}, own.flags, own.off, indexOf(flag), on);
    EXPECT_EQ(own.off, "");
    return own.flags;
}

/// `flags` of Default after typing `others` in the dialog.
auto withOthers(const wxString& flags, const wxString& others) -> wxString {
    Own own { .flags = flags };
    changeOtherFlags({}, own.flags, own.off, others);
    EXPECT_EQ(own.off, "");
    return own.flags;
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

// --- flags of a target --------------------------------------------------------

TEST(BuildFlagsTests, TargetWithoutFlagsHasThoseOfDefault) {
    EXPECT_EQ(combineFlags("-g  -vec 2 -exx", "", ""), "-g -vec 2 -exx");
    EXPECT_EQ(combineFlags("", " -foo  -g", ""), " -foo  -g"); // as it is written
    EXPECT_EQ(combineFlags("-g -mt", "-w all", ""), "-g -mt -w all");
}

TEST(BuildFlagsTests, TargetTurnsAFlagOff) {
    EXPECT_EQ(combineFlags("-g -exx -mt", "", "-g"), "-exx -mt");
    EXPECT_EQ(combineFlags("-g -g", "-O 2", "-g -exx"), "-O 2"); // one that isn't on doesn't matter
    // Also one without a checkbox, which only the file can say.
    EXPECT_EQ(combineFlags("-g -vec 2 -fancy", "", "-vec 2"), "-g -fancy");
}

TEST(BuildFlagsTests, OwnFlagReplacesTheOnesItExcludes) {
    EXPECT_EQ(combineFlags("-g -exx", "-e", ""), "-g -e"); // for fbc -exx would win
    EXPECT_EQ(combineFlags("-O 2 -g", "-O 3", ""), "-g -O 3");
    EXPECT_EQ(combineFlags("-w all -w error", "-w none", ""), "-w error -w none");
    EXPECT_EQ(combineFlags("-mt", "-mt", ""), "-mt");
}

TEST(BuildFlagsTests, OwnOtherOptionsReplaceThoseOfDefault) {
    EXPECT_EQ(combineFlags("-vec 2 -g -fancy", "-vec 4", ""), "-g -vec 4");
    EXPECT_EQ(combineFlags("-vec 2 -g -fancy", "-mt", ""), "-vec 2 -g -fancy -mt"); // -mt has a checkbox
}

TEST(BuildFlagsTests, ClickOnAFlagChangesItAndTheNextGoesBack) {
    const wxString defaults = "-g -exx -vec 2";
    const Own nothing {};
    EXPECT_EQ(clicked(defaults, nothing, "-g"), (Own { .off = "-g" }));
    EXPECT_EQ(clicked(defaults, nothing, "-mt"), (Own { .flags = "-mt" }));
    EXPECT_EQ(clicked(defaults, nothing, "-e"), (Own { .flags = "-e" }));
    EXPECT_EQ(clicked(defaults, nothing, "-exx"), (Own { .off = "-exx" }));
    for (const auto& known : kKnownFlags) {
        EXPECT_EQ(clicked(defaults, clicked(defaults, nothing, known.flag), known.flag), nothing) << known.flag;
    }
}

TEST(BuildFlagsTests, OnlyWhatDiffersFromDefaultIsKept) {
    const wxString defaults = "-g -exx";
    // Back to the flag of Default by choosing it, instead of clicking the other one again.
    EXPECT_EQ(clicked(defaults, { .flags = "-e" }, "-exx"), Own {});
    // From off to another one of the group: that replaces it, so it needs not be turned off.
    EXPECT_EQ(clicked(defaults, { .off = "-exx" }, "-ex"), (Own { .flags = "-ex" }));
    EXPECT_EQ(clicked(defaults, { .flags = "-w all -w error" }, "-w pedantic"), (Own { .flags = "-w error -w pedantic" }));
    // What the file has twice goes with the first click.
    EXPECT_EQ(clicked(defaults, { .flags = "-g" }, "-g"), (Own { .off = "-g" }));
}

TEST(BuildFlagsTests, ClickLeavesTheOtherFlagsAsTheyAre) {
    const Own own { .flags = "-vec  4 -O 2", .off = "-fancy  -g" };
    EXPECT_EQ(clicked("-g -exx -fancy", own, "-mt"), (Own { .flags = "-vec 4 -O 2 -mt", .off = "-fancy  -g" }));
    EXPECT_EQ(clicked("-g -exx -fancy", own, "-g"), (Own { .flags = "-vec  4 -O 2", .off = "-fancy" }));
}

TEST(BuildFlagsTests, OtherOptionsOfATarget) {
    const auto typed = [](Own own, const wxString& text) {
        changeOtherFlags("-g -vec 2 -exx", own.flags, own.off, text);
        return own;
    };
    EXPECT_EQ(typed({ .flags = "-mt" }, "-vec 4"), (Own { .flags = "-mt -vec 4" }));
    EXPECT_EQ(typed({ .flags = "-mt -vec 4" }, " -vec  2"), (Own { .flags = "-mt" })); // as in Default
    EXPECT_EQ(typed({ .flags = "-mt -vec 4" }, ""), (Own { .flags = "-mt" }));
    // One with a checkbox works like a click on that.
    EXPECT_EQ(typed({ .off = "-g" }, "-g -e -vec 4"), (Own { .flags = "-e -vec 4" }));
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

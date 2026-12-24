//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <gtest/gtest.h>
#include "workspace/BuildSettings.hpp"

using namespace fbide;

namespace {
using Texts = std::vector<wxString>;
using Subsystem = TargetSettings::Subsystem;

const BuildTarget::Id kRelease { "q7Lm2Xc" };

/// Settings with one target, Release.
auto withTarget(TargetSettings defaults, TargetSettings own) -> BuildSettings {
    BuildSettings settings;
    settings.defaults = std::move(defaults);
    settings.targets = { { .id = kRelease, .name = "Release", .settings = std::move(own) } };
    return settings;
}
} // namespace

// --- targets -----------------------------------------------------------------

TEST(BuildSettingsTests, NewProjectHasDebugAndRelease) {
    EXPECT_TRUE(BuildSettings {}.targets.empty()); // unlike a project from before
    const auto settings = makeNewProjectSettings();
    EXPECT_EQ(settings.defaults, TargetSettings {});
    ASSERT_EQ(settings.targets.size(), 2U);
    EXPECT_EQ(settings.targets[0].name, "Debug");
    EXPECT_EQ(settings.targets[0].settings.flags, "-g -exx");
    EXPECT_EQ(settings.targets[1].name, "Release");
    EXPECT_EQ(settings.targets[1].settings.flags, "-O 2");
    EXPECT_NE(settings.targets[0].id, settings.targets[1].id);
    EXPECT_EQ(settings.findTarget(settings.targets[1].id), &settings.targets[1]);
    EXPECT_EQ(settings.findTarget({}), nullptr);
}

// --- inheritance --------------------------------------------------------------

TEST(BuildSettingsTests, TargetWithoutSettingsIsLikeDefault) {
    const TargetSettings defaults {
        .name = "a", .output = "b", .subsystem = Subsystem::Gui, .defines = { "c" }, .includes = { "d" }, .libraries = { "e" }, .libraryPaths = { "f" }, .flags = "-g -vec 2", .linkerFlags = "h", .assemblerFlags = "i", .cFlags = "j", .before = "k", .after = "l", .runDir = "m", .publicIncludes = { "n" }, .publicDefines = { "o" }
    };
    EXPECT_EQ(combineSettings(defaults, {}), defaults);
    EXPECT_EQ(combineSettings({}, defaults), defaults);
}

TEST(BuildSettingsTests, OwnTextsReplaceThoseOfDefault) {
    const TargetSettings defaults {
        .name = "name", .output = "bin", .subsystem = Subsystem::Console, .linkerFlags = "--stats", .assemblerFlags = "-W", .cFlags = "-O1", .before = "gen", .after = "pack", .runDir = "data"
    };
    const TargetSettings own {
        .name = "own", .output = "out", .subsystem = Subsystem::Gui, .linkerFlags = "--large", .assemblerFlags = "-a", .cFlags = "-O3", .before = "own gen", .after = "own pack", .runDir = "own data"
    };
    EXPECT_EQ(combineSettings(defaults, own), own);
    // Each on its own.
    const auto result = combineSettings(defaults, { .output = "out", .cFlags = "-O3" });
    EXPECT_EQ(result.output, "out");
    EXPECT_EQ(result.cFlags, "-O3");
    EXPECT_EQ(result.name, "name");
    EXPECT_EQ(result.linkerFlags, "--stats");
    EXPECT_EQ(result.subsystem, Subsystem::Console);
}

TEST(BuildSettingsTests, OwnListsComeAfterThoseOfDefault) {
    const TargetSettings defaults { .includes = { "inc", "gen" }, .libraries = { "z" }, .libraryPaths = { "lib" }, .publicIncludes = { "api" } };
    const auto result = combineSettings(defaults, { .includes = { "own", "inc" }, .libraries = { "X11" }, .publicIncludes = { "api2" } });
    EXPECT_EQ(result.includes, (Texts { "inc", "gen", "own", "inc" }));
    EXPECT_EQ(result.libraries, (Texts { "z", "X11" }));
    EXPECT_EQ(result.libraryPaths, Texts { "lib" });
    EXPECT_EQ(result.publicIncludes, (Texts { "api", "api2" }));
}

TEST(BuildSettingsTests, OwnDefineReplacesTheOneWithItsName) {
    const Texts defaults { "LOG=0", "LOGFILE", "TITLE=\"a=b\"" };
    const Texts own { "title=\"win\"", "LOG" };
    const Texts expected { "LOGFILE", "title=\"win\"", "LOG" };
    EXPECT_EQ(combineSettings({ .defines = defaults }, { .defines = own }).defines, expected);
    EXPECT_EQ(combineSettings({ .publicDefines = defaults }, { .publicDefines = own }).publicDefines, expected);
    EXPECT_EQ(inheritedDefines(defaults, own), Texts { "LOGFILE" });
}

TEST(BuildSettingsTests, TargetTurnsFlagsOff) {
    const auto result = combineSettings({ .flags = "-g -exx -mt" }, { .flags = "-O 2", .flagsOff = "-g -exx" });
    EXPECT_EQ(result.flags, "-mt -O 2");
    EXPECT_EQ(result.flagsOff, "");
}

// --- tags -----------------------------------------------------------------------

TEST(BuildSettingsTests, TagsAreReplaced) {
    const auto settings = withTarget(
        {
            .name = "<$name>-<$target>",
            .output = "bin/<$system>",
            .defines = { "SYSTEM=<$system>" },
            .includes = { "gen/<$target>/<$name>" },
            .flags = "-map <$name>.map",
            .linkerFlags = "-Map=<$name>.txt",
            .before = "make <$system>",
        },
        { .flags = "-O 2", .runDir = "run/<$target>" }
    );

    const auto release = resolveSettings(settings, kRelease, "linux-x86_64", "my app");
    EXPECT_EQ(release.name, "my app-Release"); // in the name it means the default
    EXPECT_EQ(release.output, "bin/linux-x86_64");
    EXPECT_EQ(release.runDir, "run/Release");
    EXPECT_EQ(release.includes, Texts { "gen/Release/my app-Release" });
    EXPECT_EQ(release.defines, Texts { "SYSTEM=linux-x86_64" });
    EXPECT_EQ(release.flags, "-map \"my app-Release.map\" -O 2");
    EXPECT_EQ(release.linkerFlags, "-Map=my app-Release.txt");
    EXPECT_EQ(release.before, "make linux-x86_64");

    // Also for an id that the project doesn't have.
    for (const auto id : { BuildTarget::Id {}, BuildTarget::Id { "a4Tn8Rw" } }) {
        const auto result = resolveSettings(settings, id, "win64", "demo");
        EXPECT_EQ(result.name, "demo-Default");
        EXPECT_EQ(result.output, "bin/win64");
        EXPECT_EQ(result.flags, "-map demo-Default.map");
    }
    EXPECT_EQ(resolveSettings({}, {}, "win64", "demo").name, "demo");
}

// --- makeArguments ----------------------------------------------------------

TEST(BuildSettingsTests, Arguments) {
    TargetSettings settings;
    settings.subsystem = TargetSettings::Subsystem::Gui;
    settings.defines = { "DEMO", R"(TITLE="My app")" };
    settings.includes = { "inc", "my inc" };
    settings.libraries = { "z" };
    settings.libraryPaths = { "my libs" };
    settings.linkerFlags = "--stats,--large --verbose";
    settings.assemblerFlags = "-W";
    settings.cFlags = "-ffast-math";
    settings.flags = R"(-O 2 -map "my app.map")";
    const Texts common {
        "-d", "DEMO", "-d", R"(TITLE="My app")", "-i", "inc", "-i", "my inc", "-l", "z", "-p", "my libs",
        "-Wl", "--stats,--large --verbose", "-Wa", "-W", "-Wc", "-ffast-math", "-O", "2", "-map", "my app.map"
    };
    EXPECT_EQ(makeArguments(settings, FbcSystem::Family::Linux), common);
    Texts windows { "-s", "gui" };
    windows.insert(windows.end(), common.begin(), common.end());
    EXPECT_EQ(makeArguments(settings, FbcSystem::Family::Windows), windows);
    EXPECT_EQ(makeArguments({}, FbcSystem::Family::Windows), Texts {});
}

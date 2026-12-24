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
} // namespace

// --- targets -----------------------------------------------------------------

TEST(BuildSettingsTests, NewProjectHasDebugAndRelease) {
    const auto settings = makeNewProjectSettings();
    ASSERT_EQ(settings.targets.size(), 2U);
    EXPECT_EQ(settings.targets[0].name, "Debug");
    EXPECT_EQ(settings.targets[0].settings, TargetSettings { .flags = "-g -exx" });
    EXPECT_EQ(settings.targets[1].name, "Release");
    EXPECT_EQ(settings.targets[1].settings, TargetSettings { .flags = "-O 2" });
    EXPECT_NE(settings.targets[0].id, settings.targets[1].id);
}

TEST(BuildSettingsTests, ThereIsAlwaysATarget) {
    ASSERT_EQ(BuildSettings {}.targets.size(), 1U);
    EXPECT_TRUE(BuildSettings {}.targets.front().id);
    const auto settings = makeNewProjectSettings();
    EXPECT_EQ(&settings.getTarget(settings.targets[1].id), &settings.targets[1]);
    EXPECT_EQ(&settings.getTarget({}), settings.targets.data());
    EXPECT_EQ(&settings.getTarget(BuildTarget::Id { "a4Tn8Rw" }), settings.targets.data());
    EXPECT_EQ(settings.findTargetId("RELEASE"), settings.targets[1].id);
    EXPECT_EQ(settings.findTargetId("Tests"), BuildTarget::Id {});
}

// --- tags -----------------------------------------------------------------------

TEST(BuildSettingsTests, TagsAreReplaced) {
    const TargetSettings settings {
        .name = "<$name>-<$target>",
        .output = "bin/<$system>",
        .defines = { "SYSTEM=<$system>" },
        .includes = { "gen/<$target>/<$name>" },
        .flags = "-map <$name>.map",
        .linkerFlags = "-Map=<$name>.txt",
        .before = "make <$system>",
        .runDir = "run/<$target>",
    };
    const auto release = resolveSettings({ .id = {}, .name = "Release", .settings = settings }, "linux-x86_64", "my app");
    EXPECT_EQ(release.name, "my app-Release"); // in the name it means the default
    EXPECT_EQ(release.output, "bin/linux-x86_64");
    EXPECT_EQ(release.runDir, "run/Release");
    EXPECT_EQ(release.includes, Texts { "gen/Release/my app-Release" });
    EXPECT_EQ(release.defines, Texts { "SYSTEM=linux-x86_64" });
    EXPECT_EQ(release.flags, "-map \"my app-Release.map\"");
    EXPECT_EQ(release.linkerFlags, "-Map=my app-Release.txt");
    EXPECT_EQ(release.before, "make linux-x86_64");
    EXPECT_EQ(resolveSettings({}, "win64", "demo"), TargetSettings { .name = "demo" });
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

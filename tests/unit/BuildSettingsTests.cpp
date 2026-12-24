//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <gtest/gtest.h>
#include "config/Value.hpp"
#include "workspace/BuildSettings.hpp"

using namespace fbide;

namespace {
using Texts = std::vector<wxString>;

const BuildTarget kWindows { .name = "win64", .platform = BuildPlatform::Windows };
const BuildTarget kLinux { .name = "linux-x86_64", .platform = BuildPlatform::Linux };

auto platform(BuildSettings& settings, const BuildPlatform which) -> BuildLayer& {
    return settings.platforms.at(std::to_underlying(which));
}
auto profile(BuildSettings& settings, const BuildProfile which) -> BuildLayer& {
    return settings.profiles.at(std::to_underlying(which));
}
} // namespace

// --- combineLayers ----------------------------------------------------------

TEST(BuildSettingsTests, ListsAndFlagsAreJoinedInTheOrderOfTheLayers) {
    BuildSettings settings;
    settings.all.defines = { "ALL" };
    settings.all.flags = "-mt";
    settings.all.linkerFlags = "--stats";
    platform(settings, BuildPlatform::Windows).defines = { "WIN", "ALL" };
    platform(settings, BuildPlatform::Windows).linkerFlags = "--large";
    platform(settings, BuildPlatform::Linux).flags = "-pic";
    profile(settings, BuildProfile::Debug).defines = { "DBG" };

    const auto debug = combineLayers(settings, kWindows, BuildProfile::Debug, "demo");
    EXPECT_EQ(debug.defines, (Texts { "WIN", "ALL", "DBG" }));
    EXPECT_EQ(debug.flags, "-mt -g -exx");
    EXPECT_EQ(debug.linkerFlags, "--stats --large");
    const auto release = combineLayers(settings, kLinux, BuildProfile::Release, "demo");
    EXPECT_EQ(release.defines, Texts { "ALL" });
    EXPECT_EQ(release.flags, "-mt -pic -O 2");
    EXPECT_EQ(release.linkerFlags, "--stats");
}

TEST(BuildSettingsTests, TheLastValueWins) {
    BuildSettings settings;
    settings.all.output = "bin";
    settings.all.runDir = "data";
    settings.all.subsystem = BuildLayer::Subsystem::Console;
    platform(settings, BuildPlatform::Windows).output = "win";
    platform(settings, BuildPlatform::Windows).subsystem = BuildLayer::Subsystem::Gui;
    profile(settings, BuildProfile::Release).output = "out";

    const auto debug = combineLayers(settings, kWindows, BuildProfile::Debug, "demo");
    EXPECT_EQ(debug.output, "win");
    EXPECT_EQ(debug.runDir, "data");
    EXPECT_EQ(debug.subsystem, BuildLayer::Subsystem::Gui);
    EXPECT_EQ(combineLayers(settings, kWindows, BuildProfile::Release, "demo").output, "out");
    const auto other = combineLayers(settings, kLinux, BuildProfile::Debug, "demo");
    EXPECT_EQ(other.output, "bin");
    EXPECT_EQ(other.subsystem, BuildLayer::Subsystem::Console);
}

TEST(BuildSettingsTests, TheLastDefineOfANameWins) {
    BuildSettings settings;
    settings.all.defines = { "LOG=0", "LOGFILE", "TITLE=\"a=b\"" };
    platform(settings, BuildPlatform::Windows).defines = { "title=\"win\"" };
    profile(settings, BuildProfile::Debug).defines = { "LOG=1" };

    EXPECT_EQ(combineLayers(settings, kWindows, BuildProfile::Debug, "demo").defines, (Texts { "LOGFILE", "title=\"win\"", "LOG=1" }));
    EXPECT_EQ(combineLayers(settings, kLinux, BuildProfile::Release, "demo").defines, settings.all.defines);
}

TEST(BuildSettingsTests, TagsAreReplaced) {
    BuildSettings settings;
    settings.all.name = "<$name>-<$profile>";
    settings.all.output = "bin/<$target>";
    settings.all.runDir = "run/<$name>";
    settings.all.includes = { "gen/<$profile>/<$name>" };
    settings.all.defines = { "TARGET=<$target>" };
    settings.all.flags = "-map <$name>.map";
    settings.all.linkerFlags = "-Map=<$name>.txt";
    settings.all.before = "make <$target>";

    const auto layer = combineLayers(settings, kLinux, BuildProfile::Release, "my app");
    EXPECT_EQ(layer.name, "my app-release"); // in the name it means the default
    EXPECT_EQ(layer.output, "bin/linux-x86_64");
    EXPECT_EQ(layer.runDir, "run/my app-release");
    EXPECT_EQ(layer.includes, Texts { "gen/release/my app-release" });
    EXPECT_EQ(layer.defines, Texts { "TARGET=linux-x86_64" });
    EXPECT_EQ(layer.flags, "-map \"my app-release.map\" -O 2");
    EXPECT_EQ(layer.linkerFlags, "-Map=my app-release.txt");
    EXPECT_EQ(layer.before, "make linux-x86_64");
    EXPECT_EQ(combineLayers({}, kLinux, BuildProfile::Debug, "demo").name, "demo");
}

// --- makeArguments ----------------------------------------------------------

TEST(BuildSettingsTests, Arguments) {
    BuildLayer layer;
    layer.subsystem = BuildLayer::Subsystem::Gui;
    layer.defines = { "DEMO", R"(TITLE="My app")" };
    layer.includes = { "inc", "my inc" };
    layer.libraries = { "z" };
    layer.libraryPaths = { "my libs" };
    layer.linkerFlags = "--stats,--large --verbose";
    layer.assemblerFlags = "-W";
    layer.cFlags = "-ffast-math";
    layer.flags = R"(-O 2 -map "my app.map")";
    const Texts common {
        "-d", "DEMO", "-d", R"(TITLE="My app")", "-i", "inc", "-i", "my inc", "-l", "z", "-p", "my libs",
        "-Wl", "--stats,--large --verbose", "-Wa", "-W", "-Wc", "-ffast-math", "-O", "2", "-map", "my app.map"
    };
    EXPECT_EQ(makeArguments(layer, BuildPlatform::Linux), common);
    Texts windows { "-s", "gui" };
    windows.insert(windows.end(), common.begin(), common.end());
    EXPECT_EQ(makeArguments(layer, BuildPlatform::Windows), windows);
    EXPECT_EQ(makeArguments({}, BuildPlatform::Windows), Texts {});
}

// --- refused flags ----------------------------------------------------------

TEST(BuildSettingsTests, RefusedFlags) {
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

    EXPECT_EQ(refused(""), "");
    EXPECT_EQ(refused("-g -exx -mt -arch 686 -gen gcc -C -R -RR -i inc -l x"), ""); // differ in case only
    EXPECT_EQ(refused("-Wl -r -Wc -c"), "");                                        // not for fbc
    EXPECT_EQ(refused("-Wl -r -c -Wl"), "-c setByFbide");
    EXPECT_EQ(refused("-include all.bas -i @inc extra.o"), ""); // values, and a file to link
}

TEST(BuildSettingsTests, RefusedFlagIsDescribed) {
    Value locale;
    locale["project"]["build"]["refused"]["message"] = "No \"%s\".";
    locale["project"]["build"]["refused"]["configuration"] = "Because.";
    EXPECT_EQ(describeRefusedFlag("-g -target dos", locale), "No \"-target\". Because.");
    EXPECT_EQ(describeRefusedFlag("-g", locale), "");
}

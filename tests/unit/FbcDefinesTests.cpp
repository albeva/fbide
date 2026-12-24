//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <gtest/gtest.h>
#include "compiler/FbcDefines.hpp"

using namespace fbide;

TEST(FbcDefinesTests, ParsesMarkedLinesLowercased) {
    wxArrayString lines;
    lines.Add("FBDEF __FB_UNIX__");
    lines.Add("FBDEF __FB_DARWIN__");
    lines.Add("some unrelated compiler note");
    lines.Add("FBDEF __FB_64BIT__");

    const auto defs = parseFbcDefines(lines);
    EXPECT_EQ(defs.size(), 3U);
    EXPECT_TRUE(defs.contains("__fb_unix__"));
    EXPECT_TRUE(defs.contains("__fb_darwin__"));
    EXPECT_TRUE(defs.contains("__fb_64bit__"));
    EXPECT_FALSE(defs.contains("__fb_win32__"));
}

TEST(FbcDefinesTests, IgnoresLocationPrefixAndTrailingTokens) {
    wxArrayString lines;
    lines.Add("/path/fbc-defines.bas(12): FBDEF __FB_ARM__   "); // location prefix + trailing ws
    lines.Add("   FBDEF   __Fb_Linux__\textra");                 // leading ws, mixed case, extra token

    const auto defs = parseFbcDefines(lines);
    EXPECT_EQ(defs.size(), 2U);
    EXPECT_TRUE(defs.contains("__fb_arm__"));
    EXPECT_TRUE(defs.contains("__fb_linux__"));
}

TEST(FbcDefinesTests, EmptyWhenNoMarker) {
    wxArrayString lines;
    lines.Add("compiling fbc-defines.bas");
    lines.Add("");
    EXPECT_TRUE(parseFbcDefines(lines).empty());
}

TEST(FbcDefinesTests, System) {
    // What fbc 1.10.1 prints with -v.
    wxArrayString lines;
    lines.Add("FreeBASIC Compiler - Version 1.10.1 (2023-12-24), built for win64 (64bit)");
    lines.Add("standalone");
    EXPECT_FALSE(parseFbcSystem(lines).has_value());
    lines.Add("target:       linux-x86_64, x86-64, 64bit");
    lines.Add("backend:      gcc");
    EXPECT_EQ(parseFbcSystem(lines), (FbcSystem { .name = "linux-x86_64", .family = FbcSystem::Family::Linux }));
    EXPECT_EQ(parseFbcVersion(lines), lines[0]);
    lines.RemoveAt(0);
    EXPECT_EQ(parseFbcVersion(lines), "");
}

TEST(FbcDefinesTests, KnowsCmdline) {
    EXPECT_TRUE(knowsCmdline("FreeBASIC Compiler - Version 1.10.1 (2023-12-24), built for win64 (64bit)"));
    EXPECT_TRUE(knowsCmdline("FreeBASIC Compiler - Version 1.09.0 (2021-12-31), built for win32 (32bit)"));
    EXPECT_TRUE(knowsCmdline("FreeBASIC Compiler - Version 2.0"));
    EXPECT_FALSE(knowsCmdline("FreeBASIC Compiler - Version 1.08.1 (2021-07-04), built for win32 (32bit)"));
    EXPECT_FALSE(knowsCmdline("FreeBASIC Compiler - Version 0.24.0 (2012-08-19)"));
    EXPECT_TRUE(knowsCmdline("")); // not known
}

TEST(FbcDefinesTests, FamilyOfTheSystem) {
    const auto family = [](const wxString& name) {
        wxArrayString lines;
        lines.Add("target:       " + name + ", 686, 32bit");
        const auto system = parseFbcSystem(lines).value();
        EXPECT_EQ(system.name, name);
        return system.family;
    };
    for (const auto* name : { "win32", "win64", "win32-aarch64", "cygwin-x86_64" }) {
        EXPECT_EQ(family(name), FbcSystem::Family::Windows) << name;
    }
    for (const auto* name : { "freebsd-x86", "openbsd-x86_64", "dragonfly-x86_64" }) {
        EXPECT_EQ(family(name), FbcSystem::Family::FreeBSD) << name;
    }
    EXPECT_EQ(family("dos"), FbcSystem::Family::Dos);
    EXPECT_EQ(family("darwin-x86_64"), FbcSystem::Family::MacOS);
    EXPECT_EQ(family("solaris-x86_64"), FbcSystem::Family::Linux);
}

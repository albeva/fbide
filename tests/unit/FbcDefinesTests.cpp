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

TEST(FbcDefinesTests, Target) {
    // What fbc 1.10.1 prints with -v.
    wxArrayString lines;
    lines.Add("FreeBASIC Compiler - Version 1.10.1 (2023-12-24), built for win64 (64bit)");
    lines.Add("standalone");
    EXPECT_FALSE(parseFbcTarget(lines).has_value());
    lines.Add("target:       linux-x86_64, x86-64, 64bit");
    lines.Add("backend:      gcc");
    EXPECT_EQ(parseFbcTarget(lines), (BuildTarget { .name = "linux-x86_64", .platform = BuildPlatform::Linux }));
    EXPECT_EQ(parseFbcVersion(lines), lines[0]);
    lines.RemoveAt(0);
    EXPECT_EQ(parseFbcVersion(lines), "");
}

TEST(FbcDefinesTests, PlatformOfTheTarget) {
    const auto platform = [](const wxString& name) {
        wxArrayString lines;
        lines.Add("target:       " + name + ", 686, 32bit");
        const auto target = parseFbcTarget(lines).value();
        EXPECT_EQ(target.name, name);
        return target.platform;
    };
    for (const auto* name : { "win32", "win64", "win32-aarch64", "cygwin-x86_64" }) {
        EXPECT_EQ(platform(name), BuildPlatform::Windows) << name;
    }
    for (const auto* name : { "freebsd-x86", "openbsd-x86_64", "dragonfly-x86_64" }) {
        EXPECT_EQ(platform(name), BuildPlatform::FreeBSD) << name;
    }
    EXPECT_EQ(platform("dos"), BuildPlatform::Dos);
    EXPECT_EQ(platform("darwin-x86_64"), BuildPlatform::MacOS);
    EXPECT_EQ(platform("solaris-x86_64"), BuildPlatform::Linux);
}

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <gtest/gtest.h>
#include "workspace/SourceOptions.hpp"

using namespace fbide;
using Strings = std::vector<wxString>;
using OutputType = BuildSettings::OutputType;
using Subsystem = TargetSettings::Subsystem;

namespace {
auto parse(const std::string_view text) -> SourceOptions { return parseSourceOptions(text, {}); }
} // namespace

TEST(SourceOptionsTests, SplitsLikeFbc) {
    EXPECT_EQ(splitCmdline(""), Strings {});
    EXPECT_EQ(splitCmdline("  -g   -s gui "), (Strings { "-g", "-s", "gui" }));
    EXPECT_EQ(splitCmdline(R"(-x "my prog.exe" -d 'A=1 2')"), (Strings { "-x", "my prog.exe", "-d", "A=1 2" }));
    EXPECT_EQ(splitCmdline(R"(-d A="b c")"), (Strings { "-d", R"(A="b c")" }));
}

TEST(SourceOptionsTests, WhatMattersToTheOutput) {
    // As fbc 1.10.1 writes it with -pp.
    const auto options = parse("#cmdline \"-x bin/win.exe -s gui\"\n#cmdline \"-gen gcc -O 2\"\nprint 1\n");
    EXPECT_EQ(options.output, "bin/win.exe");
    EXPECT_EQ(options.subsystem, Subsystem::Gui);
    EXPECT_FALSE(options.type.has_value());
    EXPECT_EQ(options.text, "-x bin/win.exe -s gui -gen gcc -O 2");

    EXPECT_EQ(parse("#cmdline \"-x \"my prog.exe\"\"\r\n").output, "my prog.exe");
    EXPECT_EQ(parse("#cmdline \"-dll\"\n").type, OutputType::DynamicLibrary);
    EXPECT_EQ(parse("#cmdline \"-lib\"\n").type, OutputType::StaticLibrary);
    EXPECT_EQ(parse("#cmdline \"-x a -x b -s gui -s console\"\n").output, "b");
    EXPECT_EQ(parse("#cmdline \"-s gui -s console\"\n").subsystem, Subsystem::Console);
    EXPECT_EQ(parse("#cmdline \"util.bas app.rc -b more.txt\"\n").files, (Strings { "util.bas", "app.rc", "more.txt" }));
}

TEST(SourceOptionsTests, WhatDoesNot) {
    EXPECT_EQ(parse(""), SourceOptions {});
    EXPECT_EQ(parse("print \"#cmdline\"\n"), SourceOptions {});
    // Values of other options are neither files nor options.
    const auto options = parse("#cmdline \"-d -x -i inc -l gfx -p lib -Wl -dll\"\n");
    EXPECT_EQ(options.output, "");
    EXPECT_FALSE(options.type.has_value());
    EXPECT_EQ(options.files, Strings {});
}

TEST(SourceOptionsTests, Mentions) {
    EXPECT_TRUE(mentionsCmdline("#CmdLine \"-g\""));
    EXPECT_TRUE(mentionsCmdline("print 1 'the cmdline"));
    EXPECT_FALSE(mentionsCmdline("print command"));
    EXPECT_FALSE(mentionsCmdline(""));
}

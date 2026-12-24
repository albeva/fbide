//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <gtest/gtest.h>
#include "compiler/BuildCommands.hpp"
#include "compiler/CompilerConfigCatalog.hpp"
#include "config/ConfigManager.hpp"
#include "config/Value.hpp"
#include "document/Document.hpp"

using namespace fbide;
namespace fs = std::filesystem;

class BuildCommandsTests : public testing::Test {
protected:
    void SetUp() override {
        const wxLogNull quiet; // most of the configuration is missing
        const auto name = wxFileName::CreateTempFileName("fbide_commands_test");
        wxRemoveFile(name);
        m_root = fs::canonical(toFsPath(name).parent_path()) / toFsPath(name).filename();
        fs::create_directories(m_root);
        std::ofstream(m_root / "config.ini") << "version=0.5.0\n";
        m_config = std::make_unique<ConfigManager>(toWxString(m_root), toWxString(m_root), "config.ini");
        m_config->config()["compiler"]["path"] = "fb/fbc.exe";
        m_catalog = std::make_unique<CompilerConfigCatalog>(*m_config);
        m_catalog->reload();
        m_project = std::make_unique<Project>(*m_catalog, *m_config, "demo", m_root);
        m_store = m_root / "commands.local.ini";
    }

    void TearDown() override {
        m_project.reset();
        std::error_code ec;
        fs::remove_all(m_root, ec);
    }

    /// The commands for Default, or for a target with this name.
    auto commands(const wxString& target = {}) -> BuildCommands {
        if (!target.empty()) {
            m_settings.targets = { { .id = m_settings.makeTargetId(), .name = target } };
        }
        m_project->setBuildSettings(m_settings);
        auto options = m_project->getOptions();
        options.target = target.empty() ? BuildTarget::Id {} : m_settings.targets.front().id;
        m_project->setOptions(options);
        return BuildCommands::forProject(*m_project, { .name = "win64", .family = FbcSystem::Family::Windows }, *m_config);
    }

    fs::path m_root;
    fs::path m_store;
    std::unique_ptr<ConfigManager> m_config;
    std::unique_ptr<CompilerConfigCatalog> m_catalog;
    std::unique_ptr<Project> m_project;
    BuildSettings m_settings;
};

TEST_F(BuildCommandsTests, CommandsOfTheTarget) {
    EXPECT_TRUE(commands().empty());
    EXPECT_TRUE(commands().textsToAgree().empty());

    m_settings.defaults.before = "make <$target> <$system>";
    m_settings.defaults.after = "copy <$name>";
    m_settings.defaults.name = "app";
    EXPECT_EQ(commands("Fast").before, "make Fast win64");
    EXPECT_EQ(commands("Fast").after, "copy app");
    EXPECT_EQ(commands().textsToAgree(), (std::vector<wxString> { commands().before, "copy app" }));
}

TEST_F(BuildCommandsTests, Variables) {
    m_settings.defaults.before = "x";
    m_settings.defaults.name = "app";
    m_settings.defaults.output = "bin/<$target>";
    const auto all = commands("Fast");
    std::map<wxString, wxString> values(all.variables.begin(), all.variables.end());
    const auto native = [&](fs::path path) { return toWxString(path.make_preferred()); };
    EXPECT_EQ(values["FBIDE_PROJECT_DIR"], native(m_root));
    EXPECT_EQ(values["FBIDE_OUTPUT"], native(m_root / "bin/Fast/app.exe"));
    EXPECT_EQ(values["FBIDE_TARGET"], "Fast");
    EXPECT_EQ(values["FBIDE_SYSTEM"], "win64");
    EXPECT_EQ(values["FBIDE_FBC"], native(m_root / "fb/fbc.exe"));
    EXPECT_EQ(all.directory, m_root);
}

TEST_F(BuildCommandsTests, ValuesOfTheVariablesInACommand) {
    using Texts = std::vector<wxString>;
    m_settings.defaults.before = "%fbide_Target% x";
    m_settings.defaults.after = "echo $FBIDE_SYSTEM";
    EXPECT_EQ(commands("make").textsToAgree(), (Texts { "%fbide_Target% x\nFBIDE_TARGET=make", "echo $FBIDE_SYSTEM\nFBIDE_SYSTEM=win64" }));
    EXPECT_EQ(commands("evil").textsToAgree()[0], "%fbide_Target% x\nFBIDE_TARGET=evil");

    // A command that doesn't name it may still start a script that does.
    m_settings.defaults.after = "pack";
#ifdef __WXMSW__
    EXPECT_EQ(commands("a & calc").textsToAgree()[1], "pack\nFBIDE_TARGET=a & calc");
#else
    EXPECT_EQ(commands("a & calc").textsToAgree()[1], "pack");
#endif
    m_settings.defaults.before.clear();
    m_settings.defaults.after.clear();
    EXPECT_TRUE(commands("a & calc").textsToAgree().empty()); // nothing runs
}

TEST_F(BuildCommandsTests, HarmlessValueOfAnotherCommand) {
    const auto project = m_root / "demo.fbp";
    m_settings.defaults.before = "echo %FBIDE_TARGET%";
    rememberAgreed(m_store, project, commands("evil").textsToAgree());
    m_settings.defaults.before = "%FBIDE_TARGET%";
    rememberAgreed(m_store, project, commands("make").textsToAgree());
    EXPECT_TRUE(isAgreed(m_store, project, commands("make").textsToAgree()));
    EXPECT_FALSE(isAgreed(m_store, project, commands("evil").textsToAgree()));
}

TEST_F(BuildCommandsTests, Shell) {
    ASSERT_TRUE(wxSetEnv("Fbide_Output", "old"));
    const wxString command = R"(copy "a b" & echo "50%" \ !x!)";
    const auto call = makeShellCall(command, { { "FBIDE_OUTPUT", "new" } });
    wxUnsetEnv("Fbide_Output");
    EXPECT_TRUE(call.environment.contains("PATH") || call.environment.contains("Path"));
#ifdef __WXMSW__
    const auto cmd = "\"" + wxGetOSDirectory() + "\\system32\\cmd.exe\"";
    EXPECT_TRUE(call.commandLine.IsSameAs(cmd + " /D /V:ON /S /C \"2>&1 " + cmd + " /D /S /C \"!FBIDE_COMMAND!\"\"", false)) << call.commandLine;
    EXPECT_EQ(call.environment.at("FBIDE_COMMAND"), command);
    EXPECT_FALSE(call.environment.contains("Fbide_Output"));
#else
    EXPECT_EQ(call.commandLine, "/bin/sh -c \"exec 2>&1\n"
                                R"(copy \"a b\" & echo \"50%\" \\ !x!")");
#endif
    EXPECT_EQ(call.environment.at("FBIDE_OUTPUT"), "new");
}

TEST_F(BuildCommandsTests, NothingIsHidden) {
    EXPECT_EQ(showHidden("copy a b && x"), "copy a b && x");
    EXPECT_EQ(showHidden(wxString::FromUTF8("grün 日")), wxString::FromUTF8("grün 日"));
    EXPECT_EQ(showHidden("a" + wxString(' ', 300) + "b"), "a<300 spaces>b");
    EXPECT_EQ(showHidden("a\tb\nc"), "a<U+0009>b<U+000A>c");
    EXPECT_EQ(showHidden(wxString("a") + wxUniChar(0x202E) + "b" + wxUniChar(0x200B) + wxUniChar(0xA0)), "a<U+202E>b<U+200B><U+00A0>");
    for (const auto code : { 0x180B, 0x180D, 0xFFF9, 0xFFFB }) {
        EXPECT_EQ(showHidden(wxUniChar(code)), wxString::Format("<U+%04X>", static_cast<unsigned>(code)));
    }
#ifdef __WXMSW__
    EXPECT_EQ(showHidden(wxUniChar(0xE0041)), "<U+DB40><U+DC41>");
#else
    EXPECT_EQ(showHidden(wxUniChar(0xE0041)), "<U+E0041>");
#endif
}

TEST_F(BuildCommandsTests, AgreedToExactlyThis) {
    const auto project = m_root / "demo.fbp";
    const std::vector<wxString> texts {
        R"(copy "%FBIDE_OUTPUT%" "C:\new folder\" $HOME ; # = [x])",
        "  two  spaces ",
        wxString::FromUTF8("grün\t日\nline"),
        "\"quoted\"",
    };
    EXPECT_FALSE(isAgreed(m_store, project, texts));
    rememberAgreed(m_store, project, texts);
    EXPECT_TRUE(isAgreed(m_store, project, texts));
    for (const auto& text : texts) {
        EXPECT_TRUE(isAgreed(m_store, project, { text }));
        for (const auto& other : { text + " ", " " + text, text.Upper(), text + "\\", text.Left(text.length() - 1) }) {
            EXPECT_TRUE(other == text || !isAgreed(m_store, project, { other })) << other;
        }
    }
    EXPECT_FALSE(isAgreed(m_store, project, { texts[0], "new" }));
    EXPECT_FALSE(isAgreed(m_store, m_root / "other.fbp", { texts[0] }));
}

TEST_F(BuildCommandsTests, SeveralProjectsAndTexts) {
    const auto one = m_root / "one.fbp";
    const auto two = m_root / wxString::FromUTF8("zwei ü.fbp").ToStdWstring();
    rememberAgreed(m_store, one, { "a", "b" });
    rememberAgreed(m_store, two, { "c" });
    rememberAgreed(m_store, one, { "b", "d" }); // another target
    EXPECT_TRUE(isAgreed(m_store, one, { "a", "b", "d" }));
    EXPECT_FALSE(isAgreed(m_store, one, { "c" }));
    EXPECT_TRUE(isAgreed(m_store, two, { "c" }));
    EXPECT_FALSE(isAgreed(m_store, two, { "a" }));

    std::ofstream(m_store, std::ios::binary) << "no such file\x01\xFF";
    EXPECT_FALSE(isAgreed(m_store, one, { "a" }));
}

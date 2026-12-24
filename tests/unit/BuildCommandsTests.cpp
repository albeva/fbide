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
    std::unique_ptr<ConfigManager> m_config;
    std::unique_ptr<CompilerConfigCatalog> m_catalog;
    std::unique_ptr<Project> m_project;
    BuildSettings m_settings;
};

TEST_F(BuildCommandsTests, CommandsOfTheTarget) {
    EXPECT_TRUE(commands().empty());

    m_settings.defaults.before = "make <$target> <$system>";
    m_settings.defaults.after = "copy <$name>";
    m_settings.defaults.name = "app";
    EXPECT_EQ(commands("Fast").before, "make Fast win64");
    EXPECT_EQ(commands("Fast").after, "copy app");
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

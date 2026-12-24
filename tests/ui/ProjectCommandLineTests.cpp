//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "IdeTest.hpp"
#include "compiler/CompilerConfigCatalog.hpp"
#include "compiler/CompilerManager.hpp"
#include "compiler/ProjectCommand.hpp"
#include "document/DocumentPath.hpp"

using namespace fbide;
namespace fs = std::filesystem;

/// Runs `fbide build`, `run` and `clean` as `App` does, without a main frame. This program plays the
/// compiler and the program that was built, see uimain.cpp.
class ProjectCommandLineTests : public IdeTest {
protected:
    using Action = ProjectCommand::Action;

    void SetUp() override {
        createContext();
        const auto self = wxStandardPaths::Get().GetExecutablePath();
        auto& config = m_ctx->getConfigManager().config();
        config["compiler"]["path"] = self;
        config["compiler"]["compileCommand"] = R"("<$fbc>" "<$file>")";
        config["compiler"]["runCommand"] = "\"" + self + "\" --record-run \"" + toWxString(m_dir / "run.txt") + "\" <$param>";
        m_ctx->getCompilerManager().catalog().reload();

        write("main.bas", "'main\n");
        write("util.bas", "'util\n");
        write("demo.fbp", "format=1\nname=Demo\nsession=.fbide/session.ini\n"
                          "[files]\nd4Rb9nW=main.bas\nk9Wq2Nd=util.bas\n"
                          "[build]\nmain=d4Rb9nW\n"
                          "[targets]\na4Tn8Rw=Debug\nq7Lm2Xc=Release\n"
                          "[targets/a4Tn8Rw]\nname=demo\noutput=bin/debug\n"
                          "[targets/q7Lm2Xc]\nname=demo\noutput=bin/release\n");
    }

    void write(const fs::path& path, const std::string& text) const {
        const auto file = m_dir / "demo" / path;
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << text;
    }

    [[nodiscard]] static auto read(const fs::path& file) -> std::string {
        std::ifstream in(file, std::ios::binary);
        return { std::istreambuf_iterator(in), {} };
    }

    [[nodiscard]] auto exists(const fs::path& path) const -> bool { return fs::exists(m_dir / "demo" / path); }

    /// The program, for one of the targets.
    [[nodiscard]] static auto program(const std::string& target) -> fs::path {
        return fs::path("bin") / target / "demo.exe"; // the fake compiler is for win64
    }

    void start(const Action action, const wxString& target = {}, const std::string& file = "demo.fbp") {
        m_exitCode.reset();
        m_command = std::make_unique<ProjectCommand>(
            *m_ctx,
            ProjectCommand::Options { .action = action, .file = toWxString(m_dir / "demo" / file), .target = target },
            [this](const int exitCode) { m_exitCode = exitCode; }
        );
        m_command->start();
    }

    /// The exit code; -1 when it doesn't end.
    auto finish() -> int {
        pumpUntil([this] { return m_exitCode.has_value(); }, 20000);
        return m_exitCode.value_or(-1);
    }

    auto run(const Action action, const wxString& target = {}, const std::string& file = "demo.fbp") -> int {
        start(action, target, file);
        return finish();
    }

    std::unique_ptr<ProjectCommand> m_command;
    std::optional<int> m_exitCode;
};

TEST_F(ProjectCommandLineTests, BuildsAndCleans) {
    const auto project = read(m_dir / "demo" / "demo.fbp");
    EXPECT_EQ(run(Action::Build), 0);
    EXPECT_TRUE(exists(program("debug")));
    EXPECT_FALSE(fs::exists(m_dir / "run.txt"));
    EXPECT_EQ(run(Action::Build), 0); // nothing to do
    EXPECT_EQ(run(Action::Clean), 0);
    EXPECT_FALSE(exists(program("debug")));
    EXPECT_EQ(run(Action::Clean), 0);

    EXPECT_EQ(m_ctx->getUIManager().getMainFrame(), nullptr);
    EXPECT_EQ(read(m_dir / "demo" / "demo.fbp"), project);
}

TEST_F(ProjectCommandLineTests, FailsWhenTheBuildDoes) {
    write("util.bas", "'error\n");
    EXPECT_EQ(run(Action::Build), 1);
    EXPECT_EQ(run(Action::Run), 1);
    EXPECT_FALSE(exists(program("debug")));
    EXPECT_FALSE(fs::exists(m_dir / "run.txt"));

    write("util.bas", "'gone\n"); // for the linker
    EXPECT_EQ(run(Action::Build), 1);

    write("util.bas", "'util\n");
    EXPECT_EQ(run(Action::Build), 0);
}

TEST_F(ProjectCommandLineTests, RunsWhatItHasBuilt) {
    const auto folder = canonicalizePath(m_dir / "demo" / "bin" / "debug").generic_string();
    EXPECT_EQ(run(Action::Run), 0);
    EXPECT_TRUE(exists(program("debug")));
    EXPECT_EQ(read(m_dir / "run.txt").substr(0, folder.size()), folder);

    write(".fbide/options.ini", "parameters=\"one exit=7\"\n");
    EXPECT_EQ(run(Action::Run), 7);
    EXPECT_NE(read(m_dir / "run.txt").find("one"), std::string::npos);
}

TEST_F(ProjectCommandLineTests, UsesAnotherTargetOnlyForItself) {
    ASSERT_EQ(run(Action::Build), 0);
    const auto options = read(m_dir / "demo" / ".fbide" / "options.ini");
    EXPECT_FALSE(exists(program("release")));

    EXPECT_EQ(run(Action::Build, "Release"), 0);
    EXPECT_TRUE(exists(program("release")));
    EXPECT_EQ(run(Action::Clean, "Release"), 0);
    EXPECT_FALSE(exists(program("release")));
    EXPECT_TRUE(exists(program("debug")));
    EXPECT_EQ(read(m_dir / "demo" / ".fbide" / "options.ini"), options);
}

TEST_F(ProjectCommandLineTests, RefusesWhatItCannotDo) {
    EXPECT_EQ(run(Action::Build, "Nightly"), 1);
    EXPECT_EQ(run(Action::Build, {}, "other.fbp"), 1);
    write("library.fbp", "format=1\nname=Library\nsession=.fbide/library/session.ini\n[files]\nk9Wq2Nd=util.bas\n[build]\ntype=staticLibrary\n");
    EXPECT_EQ(run(Action::Run, {}, "library.fbp"), 1);
    // The window asks which one is the main file.
    write("unclear.fbp", "format=1\nname=Unclear\nsession=.fbide/unclear/session.ini\n[files]\nd4Rb9nW=one.bas\nk9Wq2Nd=two.bas\n");
    write("one.bas", "'one\n");
    write("two.bas", "'two\n");
    EXPECT_EQ(run(Action::Build, {}, "unclear.fbp"), 1);
    // And whether to open the settings.
    m_ctx->getConfigManager().config()["compiler"]["path"] = "";
    m_ctx->getCompilerManager().catalog().reload();
    EXPECT_EQ(run(Action::Build), 1);
}

TEST_F(ProjectCommandLineTests, BuildsTheProjectsItUses) {
    write("lib/lib.bas", "'lib\n");
    write("lib/lib.fbp", "format=1\nname=lib\nsession=.fbide/session.ini\n[files]\nb7Kd3Pz=lib.bas\n[build]\ntype=staticLibrary\nname=lib\n");
    write("user.fbp", "format=1\nname=User\nsession=.fbide/user/session.ini\n[files]\nd4Rb9nW=main.bas\n"
                      "[build]\nmain=d4Rb9nW\nname=user\n[dependencies]\nh3Vn5Qs=lib/lib.fbp\n");
    EXPECT_EQ(run(Action::Run, {}, "user.fbp"), 0);
    EXPECT_TRUE(exists("lib/liblib.a"));
    EXPECT_TRUE(exists("user.exe"));
    EXPECT_TRUE(fs::exists(m_dir / "run.txt"));

    write("lib/lib.bas", "'error\n");
    EXPECT_EQ(run(Action::Build, {}, "user.fbp"), 1);
}

TEST_F(ProjectCommandLineTests, EndsWhenInterrupted) {
    write("util.bas", "'wait\n");
    start(Action::Build);
    ASSERT_TRUE(pumpUntil([this] { return exists("util.bas.started"); }, 10000));
    EXPECT_FALSE(m_exitCode.has_value());
    m_command->interrupt();
    EXPECT_EQ(finish(), 1);
    EXPECT_FALSE(exists(program("debug")));
}

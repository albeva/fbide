//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <gtest/gtest.h>
#include "compiler/BuildTask.hpp"
#include "compiler/CompilerConfigCatalog.hpp"
#include "config/ConfigManager.hpp"
#include "config/Value.hpp"
#include "document/Document.hpp"
#include "document/DocumentPath.hpp"
#include "workspace/ProjectDependencies.hpp"

using namespace fbide;
namespace fs = std::filesystem;
using Kind = ProjectFile::Error::Kind;
using Texts = std::vector<wxString>;

namespace {
constexpr auto kStatic = "type=staticLibrary\n";
constexpr auto kDynamic = "type=dynamicLibrary\n";
/// The settings of the only target come after this.
constexpr auto kTarget = "[targets]\nq7Lm2Xc=Default\n[targets/q7Lm2Xc]\n";
} // namespace

/// Projects that use each other. Each is in a folder with its name, next to the others.
class ProjectDependenciesTests : public testing::Test {
protected:
    void SetUp() override {
        const wxLogNull quiet; // most of the configuration is missing
        const auto name = wxFileName::CreateTempFileName("fbide_uses_test");
        wxRemoveFile(name);
        m_dir = fs::canonical(toFsPath(name).parent_path()) / toFsPath(name).filename();
        write("config.ini", "version=0.5.0\n");
        m_config = std::make_unique<ConfigManager>(toWxString(m_dir), toWxString(m_dir), "config.ini");
        m_config->config()["compiler"]["other"]["name"] = "Other";
        m_catalog = std::make_unique<CompilerConfigCatalog>(*m_config);
        m_catalog->reload();
    }

    void TearDown() override {
        m_project.reset();
        std::error_code ec;
        fs::remove_all(m_dir, ec);
    }

    void write(const std::string& path, const std::string_view text) const {
        fs::create_directories((m_dir / path).parent_path());
        std::ofstream(m_dir / path, std::ios::binary) << text;
    }
    [[nodiscard]] auto file(const std::string& name) const -> fs::path { return m_dir / name / (name + ".fbp"); }

    /// Write the project `name` with this `[build]` section, and what follows it. It uses the projects `uses`.
    void make(const std::string& name, const std::string& build = {}, const std::vector<std::string>& uses = {}) const {
        auto text = "format=1\nname=" + name + "\n[build]\n" + build + "[dependencies]\n";
        for (std::size_t index = 0; index < uses.size(); index++) {
            const auto& used = uses[index];
            text += "h" + std::to_string(index) + "Vn5Qs=" + (used.ends_with(".fbp") ? used : "../" + used + "/" + used + ".fbp") + "\n";
        }
        write(name + "/" + name + ".fbp", text);
    }

    void open(const std::string& name = "app") {
        auto loaded = Project::loadFrom(file(name), *m_catalog, *m_config);
        ASSERT_TRUE(loaded.has_value());
        m_project = std::move(*loaded);
    }

    /// The names of the projects that the open one needs, in the order in which they are built.
    [[nodiscard]] auto order() const -> wxString {
        wxString names;
        for (const auto& project : m_project->getDependencies()->projects) {
            names += (names.empty() ? "" : " ") + project->getName();
        }
        return names;
    }

    /// The problems, such as `loop app a app; unreadable app x`.
    [[nodiscard]] auto problems() const -> wxString {
        wxString text;
        for (const auto& problem : m_project->getDependencies()->problems) {
            text += (text.empty() ? "" : "; ") + wxString(problem.error ? "unreadable" : "loop");
            for (const auto& path : problem.files) {
                text += " " + toWxString(path.stem());
            }
        }
        return text;
    }

    /// `paths` relative to the folder with all projects, with '/' and a space between them.
    [[nodiscard]] auto names(const std::vector<fs::path>& paths) const -> std::string {
        std::string text;
        for (const auto& path : paths) {
            text += (text.empty() ? "" : " ") + path.lexically_relative(m_dir).generic_string();
        }
        return text;
    }

    [[nodiscard]] auto settings() const -> TargetSettings {
        auto result = m_project->getTargetSettings(m_system);
        std::ranges::for_each(result.includes, [](wxString& folder) { folder.Replace("\\", "/"); });
        return result;
    }

    /// The arguments for the output, with '/' in paths.
    [[nodiscard]] auto arguments() const -> wxString {
        auto text = CompileCommand::joinTokens(makeOutputArguments(*m_project, m_system));
        text.Replace("\\", "/");
        return text;
    }

    [[nodiscard]] auto get(const wxString& name) const -> const Project& {
        const auto& all = m_project->getDependencies()->projects;
        return **std::ranges::find_if(all, [&](const auto& project) { return project->getName() == name; });
    }

    fs::path m_dir;
    std::unique_ptr<ConfigManager> m_config;
    std::unique_ptr<CompilerConfigCatalog> m_catalog;
    std::unique_ptr<Project> m_project;
    FbcSystem m_system { .name = "win64", .family = FbcSystem::Family::Windows };
};

// --- which projects, and in which order --------------------------------------

TEST_F(ProjectDependenciesTests, EachAfterTheOnesThatItUses) {
    make("base", kStatic);
    make("net", kStatic, { "base" });
    make("gui", kStatic, { "net", "base" });
    make("app", {}, { "gui", "net" });
    open();
    EXPECT_EQ(order(), "base net gui");
    EXPECT_EQ(problems(), "");
    EXPECT_EQ(m_project->getDependencies()->used.size(), 2U);
    open("base");
    EXPECT_EQ(order(), "");
}

TEST_F(ProjectDependenciesTests, ProjectReachedByOtherPathsIsBuiltOnce) {
    make("base", kStatic);
    make("net", kStatic, { "../app/../base/base.fbp" });
    make("gui", kStatic, { file("base").generic_string() });
    std::vector<std::string> uses { "gui", "net", "base" };
#ifdef __WXMSW__
    uses.emplace_back("../BASE/Base.FBP");
#endif
    make("app", {}, uses);
    open();
    EXPECT_EQ(order(), "base gui net");
    EXPECT_EQ(m_project->getUsedLibraries(m_system).linked.size(), 3U);
}

TEST_F(ProjectDependenciesTests, Loops) {
    make("app", {}, { "app" });
    open();
    EXPECT_EQ(problems(), "loop app app");
    EXPECT_EQ(order(), "");

    make("app", {}, { "a", "ok" });
    make("a", kStatic, { "b" });
    make("b", kStatic, { "app" });
    make("ok", kStatic);
    open();
    EXPECT_EQ(problems(), "loop app a b app");
    EXPECT_EQ(order(), "b a ok");
    EXPECT_NE(settings().name, ""); // doesn't go round for ever

    make("b", kStatic, { "a" }); // without the open one
    open();
    EXPECT_EQ(problems(), "loop a b a");
    const auto text = describeProblem(m_project->getDependencies()->problems.front(), m_config->locale());
    const auto line = [&](const char* name) { return "\n" + toWxString(file(name)); };
    EXPECT_TRUE(text.EndsWith("\n" + line("a") + line("b") + line("a"))) << text;
}

TEST_F(ProjectDependenciesTests, MissingAndDamagedOnes) {
    make("app", {}, { "gone", "broken", "ok" });
    make("ok", kStatic, { "gone", "deep" });
    write("broken/broken.fbp", "format=1\n<<<<<<< ours\n");
    make("deep", kStatic, { "lost" });
    open();
    EXPECT_EQ(order(), "deep ok");
    EXPECT_EQ(problems(), "unreadable app broken; unreadable app gone; unreadable app ok deep lost"); // each once
    const auto& all = m_project->getDependencies()->problems;
    EXPECT_EQ(all[0].error->kind, Kind::MergeConflict);
    EXPECT_EQ(all[1].error->kind, Kind::Unreadable);
    EXPECT_EQ(names(m_project->getUsedLibraries(m_system).linked), "ok/libok.a deep/libdeep.a");
}

TEST_F(ProjectDependenciesTests, OtherComputersAreNotContacted) {
#ifdef __WXMSW__
    const auto local = "//?/" + file("ok").generic_string(); // works without a network
#else
    const auto local = "/" + file("ok").generic_string();
#endif
    make("ok", kStatic);
    for (const auto& path : { std::string("//server.invalid/share/a.fbp"), std::string(R"(\\\\server.invalid\\a.fbp)"), std::string(R"(/\\server.invalid/a.fbp)"), local }) {
        make("app", {}, { "lib" });
        write("lib/lib.fbp", "format=1\n[dependencies]\nh3Vn5Qs=" + path + "\n");
        const auto start = std::chrono::steady_clock::now();
        open();
        EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(1)) << path;
        const auto& all = m_project->getDependencies()->problems;
        ASSERT_EQ(all.size(), 1U) << path;
        ASSERT_TRUE(all[0].error.has_value()) << path;
        EXPECT_EQ(all[0].error->kind, Kind::NetworkPath) << path;
        EXPECT_EQ(all[0].files.size(), 3U);
        EXPECT_EQ(order(), "lib");
    }
}

TEST_F(ProjectDependenciesTests, FoldersOnOtherComputersDoNotDecideWhatIsAModule) {
    // The file in the first folder would hide the one of the project.
    write("far/util.bas", "");
    write("app/inc/util.bas", "");
    write("app/main.bas", "#include \"util.bas\"\n");
#ifdef __WXMSW__
    const auto remote = "//?/" + (m_dir / "far").generic_string();
#else
    const auto remote = "/" + (m_dir / "far").generic_string();
#endif
    for (const bool inLibrary : { false, true }) {
        make("lib", std::string(kStatic) + kTarget + (inLibrary ? "publicIncludes=" + remote + " ../app/inc\n" : ""));
        make("app", (inLibrary ? std::string() : kTarget + ("includes=" + remote + " inc\n")) + "[folders]\naZ3kP9q=inc\n[files]\nd4Rb9nW=main.bas\n[files/aZ3kP9q]\ne8Tz3kP=util.bas\n", { "lib" });
        open();
        EXPECT_EQ(m_project->getModules().size(), 1U) << inLibrary;
        EXPECT_EQ(settings().includes.size(), 2U);
    }
}

// --- how they are built ------------------------------------------------------

TEST_F(ProjectDependenciesTests, SameTargetAndConfiguration) {
    const std::string targets = "[targets]\nq7Lm2Xc=Debug\na4Tn8Rw=release\n";
    make("lib", kStatic + targets);
    make("plain", kStatic);
    make("app", "[targets]\nb1Lm2Xc=Debug\nb2Tn8Rw=Release\nb3Tn8Rw=Tests\n", { "lib", "plain" });
    write("lib/.fbide/options.ini", "target=q7Lm2Xc\n"); // for when that one is open
    open();
    const auto choose = [&](const int index, const wxString& configuration) {
        auto options = m_project->getOptions();
        options.target = m_project->getBuildSettings().targets[static_cast<std::size_t>(index)].id;
        options.setConfiguration(options.target, configuration);
        m_project->setOptions(options);
    };
    const auto target = [&](const wxString& name) { return get(name).getTarget().name; };
    choose(0, "other");
    EXPECT_EQ(target("lib"), "Debug");
    EXPECT_EQ(target("plain"), "Default"); // the only one
    EXPECT_EQ(get("lib").getCompilerConfig(nullptr).slug, "other");
    EXPECT_EQ(get("plain").getCompilerConfig(nullptr).slug, "other");
    EXPECT_EQ(get("lib").getBuildFolder(), m_dir / "lib" / ".fbide" / "build" / "q7Lm2Xc");
    choose(1, {});
    EXPECT_EQ(target("lib"), "release");
    EXPECT_EQ(get("lib").getBuildFolder(), m_dir / "lib" / ".fbide" / "build" / "a4Tn8Rw");
    EXPECT_NE(get("lib").getCompilerConfig(nullptr).slug, "other");
    choose(2, {});
    EXPECT_EQ(target("lib"), "Debug"); // has none with that name, so its first
}

TEST_F(ProjectDependenciesTests, NothingIsWrittenThere) {
    make("lib", kStatic);
    make("app", "[targets]\nq7Lm2Xc=Debug\n", { "lib" });
    const auto time = fs::last_write_time(file("lib"));
    open();
    auto options = m_project->getOptions();
    options.target = m_project->getBuildSettings().targets[0].id;
    options.setConfiguration(options.target, "other");
    m_project->setOptions(options);
    m_project->setName("New");
    EXPECT_TRUE(fs::exists(m_dir / "app" / ".fbide" / "options.ini"));
    EXPECT_FALSE(fs::exists(m_dir / "lib" / ".fbide"));
    EXPECT_EQ(fs::last_write_time(file("lib")), time);
}

TEST_F(ProjectDependenciesTests, LoadedAgainWhenNeeded) {
    make("lib", kStatic);
    make("app", {}, { "lib" });
    open();
    const auto before = m_project->getBuildInputs();
    make("lib", std::string(kStatic) + kTarget + "flags=-g\n");
    EXPECT_EQ(m_project->getBuildInputs(), before);
    const auto old = m_project->getDependencies(); // as a build has it
    m_project->loadDependencies();
    EXPECT_NE(m_project->getBuildInputs(), before);
    EXPECT_EQ(old->projects.front()->getName(), "lib");

    auto changed = m_project->getBuildSettings();
    changed.dependencies.clear();
    m_project->setBuildSettings(changed);
    EXPECT_EQ(order(), "");
    EXPECT_EQ(m_project->getUsedLibraries(m_system).linked.size(), 0U);
    changed.dependencies.push_back({ .id = BuildDependency::Id::generate(), .path = "sub/../../lib/lib.fbp" });
    m_project->setBuildSettings(changed);
    EXPECT_EQ(order(), "lib");

    fs::create_directories(m_dir / "elsewhere");
    fs::rename(m_dir / "app", m_dir / "elsewhere" / "app");
    m_project->followRename(m_dir / "app", m_dir / "elsewhere" / "app");
    EXPECT_EQ(order(), "lib");
    EXPECT_EQ(m_project->getBuildSettings().dependencies[0].path, "../../lib/lib.fbp");
}

TEST_F(ProjectDependenciesTests, FollowWhatIsRenamedAndDeleted) {
    make("base", kStatic);
    make("lib", kStatic);
    make("app", {}, { "lib", "sub/../../base/base.fbp" });
    open();
    const auto path = [&](const std::size_t index) { return m_project->getBuildSettings().dependencies.at(index).path; };
    fs::rename(m_dir / "lib", m_dir / "lib 2");
    m_project->followRename(m_dir / "lib", m_dir / "lib 2");
    EXPECT_EQ(path(0), "../lib 2/lib.fbp");
    EXPECT_EQ(path(1), "sub/../../base/base.fbp"); // stays as the user has it
    EXPECT_EQ(order(), "lib base");
    fs::rename(m_dir / "lib 2" / "lib.fbp", m_dir / "lib 2" / "new.fbp");
    m_project->followRename(m_dir / "lib 2" / "lib.fbp", m_dir / "lib 2" / "new.fbp");
    EXPECT_EQ(path(0), "../lib 2/new.fbp");
    EXPECT_EQ(problems(), "");

    fs::remove_all(m_dir / "base");
    m_project->followDeletion(m_dir / "base");
    EXPECT_EQ(m_project->getBuildSettings().dependencies.size(), 1U);
    m_project->followDeletion(m_dir / "lib"); // another folder
    EXPECT_EQ(order(), "lib");
    auto loaded = Project::read(file("app"), *m_catalog, *m_config);
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ((*loaded)->getBuildSettings(), m_project->getBuildSettings());
}

TEST_F(ProjectDependenciesTests, AreInTheOrderOfTheirPaths) {
    // The first has the greater id.
    make("app", {}, { "b", "c" });
    make("a", kStatic);
    make("b", kStatic);
    make("c", kStatic);
    open();
    auto changed = m_project->getBuildSettings();
    // By its id it would be the last one.
    changed.dependencies.push_back({ .id = BuildDependency::Id::parse("zzzzzzz").value(), .path = "../a/a.fbp" });
    m_project->setBuildSettings(changed);
    EXPECT_EQ(order(), "a b c");
    const auto isOnDisk = [&] {
        const auto loaded = Project::read(file("app"), *m_catalog, *m_config);
        return loaded.has_value() && (*loaded)->getBuildSettings() == m_project->getBuildSettings();
    };
    EXPECT_TRUE(isOnDisk());

    int changes = 0;
    m_project->onChange([&] { changes++; });
    m_project->setBuildSettings(changed); // only the order is another one
    EXPECT_EQ(changes, 0);
    fs::rename(m_dir / "a", m_dir / "d");
    m_project->followRename(m_dir / "a", m_dir / "d");
    EXPECT_EQ(changes, 1);
    EXPECT_EQ(order(), "b c a");
    EXPECT_TRUE(isOnDisk());
}

TEST_F(ProjectDependenciesTests, KeptWhileTheirFilesStayTheSame) {
    make("base", kStatic);
    make("lib", kStatic, { "base" });
    make("app", {}, { "lib" });
    open();
    const auto first = m_project->getDependencies();
    m_project->refreshDependencies();
    EXPECT_EQ(m_project->getDependencies(), first);
    make("base", std::string(kStatic) + kTarget + "publicDefines=MORE\n");
    m_project->refreshDependencies();
    EXPECT_NE(m_project->getDependencies(), first);
    EXPECT_EQ(settings().defines, (Texts { "MORE" }));

    fs::remove(file("base"));
    m_project->refreshDependencies();
    EXPECT_EQ(problems(), "unreadable app lib base");
    make("base", kStatic); // was missing before
    m_project->refreshDependencies();
    EXPECT_EQ(problems(), "");
}

// --- what a project gets -----------------------------------------------------

TEST_F(ProjectDependenciesTests, PublicFoldersAndDefines) {
    make("base", std::string(kStatic) + kTarget + "includes=private\ndefines=SECRET\npublicIncludes=<$system>/<$target> \"base inc\"\npublicDefines=BASE LEVEL=1 MODE=base\n");
    make("engine", std::string(kDynamic) + kTarget + "publicIncludes=.\npublicDefines=LEVEL=2 ENGINE\n", { "base" });
    make("tool", std::string(kTarget) + "publicIncludes=never\npublicDefines=NEVER\n", { "hidden" });
    make("hidden", std::string(kStatic) + kTarget + "publicIncludes=never\npublicDefines=NEVER\n");
    make("app", std::string(kTarget) + "includes=inc\ndefines=mode=own\n", { "base", "tool", "engine" });
    open();
    EXPECT_EQ(order(), "base engine hidden tool");
    EXPECT_EQ(settings().includes, (Texts { "inc", "../engine", "../base/win64/Default", "../base/base inc" }));
    EXPECT_EQ(settings().defines, (Texts { "mode=own", "LEVEL=2", "ENGINE", "BASE" }));
    EXPECT_EQ(settings().libraries.size(), 0U);
    // Each has what it uses itself.
    EXPECT_EQ(get("engine").getTargetSettings(m_system).defines, (Texts { "BASE", "LEVEL=1", "MODE=base" }));
    EXPECT_EQ(get("base").getTargetSettings(m_system).defines, (Texts { "SECRET" }));
}

TEST_F(ProjectDependenciesTests, IncludesAreFoundThroughAPublicFolder) {
    write("app/shared/code.bas", "");
    write("app/main.bas", "#include \"code.bas\"\n");
    make("lib", std::string(kStatic) + kTarget + "publicIncludes=../app/shared\n");
    make("app", "[folders]\naZ3kP9q=shared\n[files]\nd4Rb9nW=main.bas\n[files/aZ3kP9q]\ne8Tz3kP=code.bas\n", { "lib" });
    open();
    EXPECT_EQ(m_project->getModules().size(), 1U);
    auto changed = m_project->getBuildSettings();
    changed.dependencies.clear();
    m_project->setBuildSettings(changed);
    EXPECT_EQ(m_project->getModules().size(), 2U);
}

TEST_F(ProjectDependenciesTests, LibrariesToLink) {
    // app -> gui (static) -> core (dynamic) -> base (static) -> sound (dynamic)
    //     -> tool
    make("sound", std::string(kDynamic) + kTarget + "output=bin\n");
    make("base", std::string(kStatic) + kTarget + "libraryPaths=lib\n", { "sound" });
    make("core", kDynamic, { "base" });
    make("gui", std::string(kStatic) + kTarget + "libraryPaths=lib \"my lib\"\nlibraries=gfx\n", { "core" });
    make("tool");
    make("app", std::string(kTarget) + "libraryPaths=own\n", { "gui", "tool" });
    open();
    auto used = m_project->getUsedLibraries(m_system);
    EXPECT_EQ(names(used.linked), "gui/libgui.a core/libcore.dll.a"); // base is in core
    EXPECT_EQ(names(used.folders), "gui/lib gui/my lib");
    EXPECT_EQ(names(used.dynamic), "core/core.dll sound/bin/sound.dll");
    EXPECT_EQ(arguments(), "-x app.exe -p own ../gui/libgui.a ../core/libcore.dll.a -p ../gui/lib -p \"../gui/my lib\"");

    used = get("core").getUsedLibraries(m_system);
    EXPECT_EQ(names(used.linked), "base/libbase.a sound/bin/libsound.dll.a");
    used = get("gui").getUsedLibraries(m_system);
    EXPECT_EQ(used.linked.size() + used.folders.size() + used.dynamic.size(), 0U);

    m_system = { .name = "linux-x86_64", .family = FbcSystem::Family::Linux };
    EXPECT_EQ(names(m_project->getUsedLibraries(m_system).dynamic), "core/libcore.so sound/bin/libsound.so");
    EXPECT_EQ(arguments(), "-x app -p own ../gui/libgui.a -p ../core -l core -p ../gui/lib -p \"../gui/my lib\" -Wl -rpath=$ORIGIN");
}

TEST_F(ProjectDependenciesTests, LibrariesInOrder) {
    // `c` is used first, but also by `b`, so it comes after that.
    make("c", kStatic);
    make("b", kStatic, { "c" });
    make("a", kStatic, { "b" });
    make("app", {}, { "c", "a" });
    open();
    EXPECT_EQ(names(m_project->getUsedLibraries(m_system).linked), "a/liba.a b/libb.a c/libc.a");
}

TEST_F(ProjectDependenciesTests, DynamicLibrariesAreCopied) {
    make("core", std::string(kDynamic) + kTarget + "output=bin\n");
    make("local", std::string(kDynamic) + kTarget + "output=../app/out\n");
    make("app", std::string(kTarget) + "output=out\n", { "core", "local" });
    open();
    const auto prepare = [&] {
        return prepareOutputFolder(m_project->getOutputPath(m_system).parent_path(), m_project->getUsedLibraries(m_system).dynamic);
    };
    EXPECT_EQ(names({ prepare() }), "core/bin/core.dll"); // not there
    EXPECT_TRUE(fs::is_directory(m_dir / "app" / "out"));

    const auto copy = m_dir / "app" / "out" / "core.dll";
    write("core/bin/core.dll", "one");
    write("app/out/local.dll", "is in the right folder already");
    EXPECT_TRUE(prepare().empty());
    EXPECT_EQ(fs::file_size(copy), 3U);
    EXPECT_EQ(fs::last_write_time(copy), fs::last_write_time(m_dir / "core" / "bin" / "core.dll"));

    const auto time = fs::last_write_time(copy) - std::chrono::hours(1);
    fs::last_write_time(copy, time);
    EXPECT_TRUE(prepare().empty());
    EXPECT_EQ(fs::last_write_time(copy), time); // the same content
    write("core/bin/core.dll", "two");
    EXPECT_TRUE(prepare().empty());
    EXPECT_NE(fs::last_write_time(copy), time);

    write("app/file", "");
    EXPECT_EQ(prepareOutputFolder(m_dir / "app" / "file", {}), m_dir / "app" / "file"); // no folder
}

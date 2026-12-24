//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <gtest/gtest.h>
#include "compiler/BuildPlan.hpp"
#include "compiler/BuildTask.hpp"
#include "compiler/CompilerConfigCatalog.hpp"
#include "compiler/FbcOutput.hpp"
#include "compiler/ResourceScript.hpp"
#include "config/ConfigManager.hpp"
#include "config/Value.hpp"
#include "document/Document.hpp"
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

using namespace fbide;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {
auto readFile(const fs::path& path) -> std::string {
    std::ifstream in(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(in), {} };
}
void writeFile(const fs::path& path, const std::string_view text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}
} // namespace

/// A project that is built without a compiler: the test writes what it would.
class BuildPlanTests : public testing::Test {
protected:
    void SetUp() override {
        const wxLogNull quiet; // most of the configuration is missing
        const auto name = wxFileName::CreateTempFileName("fbide_plan_test");
        wxRemoveFile(name);
        m_root = fs::canonical(toFsPath(name).parent_path()) / toFsPath(name).filename();
        write("config.ini", "version=0.5.0\n");
        write("fbc.exe", "compiler 1");
        m_config = std::make_unique<ConfigManager>(toWxString(m_root), toWxString(m_root), "config.ini");
        m_config->config()["compiler"]["path"] = "fbc.exe";
        setTemplate(R"("<$fbc>" "<$file>")");

        // The program, with two modules and an include that includes another one.
        m_project = std::make_unique<Project>(*m_catalog, *m_config, "demo", m_root);
        write("inc/deep.bi", "deep 1");
        write("inc/util.bi", "util 1");
        add("main.bas");
        add("src/a.bas");
        add("src/b.bas");
        m_includes["main.bas"] = { "inc/util.bi", "inc/deep.bi" };
        m_includes["src/a.bas"] = { "inc/deep.bi" };
        m_settings.targets.front().settings.name = "app";
        m_settings.targets.front().settings.output = "bin";
        m_settings.targets.front().settings.libraryPaths = { "lib" };
        m_project->setBuildSettings(m_settings);
    }

    void TearDown() override {
        m_project.reset();
        std::error_code ec;
        fs::remove_all(m_root, ec);
    }

    void write(const std::string& path, const std::string_view text) const { writeFile(at(path), text); }
    [[nodiscard]] auto at(const std::string& path) const -> fs::path { return m_root / toFsPath(wxString::FromUTF8(path)); }

    /// Write other content without a change of size and time.
    void writeInSecret(const std::string& path, const std::string_view text) const {
        const auto time = fs::last_write_time(at(path));
        ASSERT_EQ(fs::file_size(at(path)), text.size());
        write(path, text);
        fs::last_write_time(at(path), time);
    }
    void changeTime(const std::string& path, const std::chrono::seconds by) const {
        fs::last_write_time(at(path), fs::last_write_time(at(path)) + by);
    }

    auto add(const std::string& path) const -> Project::Node* {
        write(path, "source of " + path);
        return m_project->addExisting(at(path)).value();
    }
    [[nodiscard]] auto node(const std::string& path) const -> Project::Node* { return m_project->findByPath(at(path)); }

    void setTemplate(const wxString& text) {
        m_config->config()["compiler"]["compileCommand"] = text;
        if (m_catalog == nullptr) {
            m_catalog = std::make_unique<CompilerConfigCatalog>(*m_config);
        }
        m_catalog->reload();
    }
    void changeSettings(const std::function<void(BuildSettings&)>& change) {
        change(m_settings);
        m_project->setBuildSettings(m_settings);
    }

    [[nodiscard]] auto recordPath() const -> fs::path { return m_project->getBuildFolder() / "record.txt"; }

    [[nodiscard]] auto describe() const -> BuildRequest {
        const auto modules = m_project->getModules();
        return describeBuild(*m_project, modules, m_project->getMainFile(modules), m_system, *m_config);
    }
    [[nodiscard]] auto plan(BuildRecord& record) const -> BuildPlan {
        return planBuild(describe(), record, false);
    }
    [[nodiscard]] auto clean() const -> CleanResult { return cleanBuild(BuiltFiles::of(*m_project, m_system)); }

    /// Whether the build ends before `step`, as if the user stopped it.
    using Stop = std::function<bool(const std::string& step)>;

    /// Build, and return what was done and why, such as `main.bas: unknown; link: compiled main.bas`.
    /// `during` is called while each step runs, with its name.
    auto build(const std::function<void(const std::string&)>& during = {}, const Stop& stop = {}) -> std::string {
        auto record = BuildRecord::load(recordPath(), m_root);
        auto todo = plan(record);
        std::string done;
        const auto log = [&](const std::string& name, const BuildReason& reason) {
            done += (done.empty() ? "" : "; ") + name + ": " + reason.key + (reason.file.empty() ? "" : " " + reason.file.utf8_string());
        };
        const auto run = [&] {
            for (const auto& step : todo.compile) {
                const auto name = shortName(step.source, m_root);
                if (stop && stop(name)) {
                    return;
                }
                log(name, step.reason);
                std::vector<fs::path> includes;
                for (const auto& include : m_includes[name]) {
                    includes.push_back(at(include));
                }
                if (step.isResource) {
                    EXPECT_FALSE(fs::exists(step.object)); // else fbc fails
                    includes = findResourceFiles(step.source, todo.directory);
                }
                writeFile(step.object, "object " + std::to_string(++m_count));
                if (during) {
                    during(name);
                }
                EXPECT_TRUE(finishCompile(todo, step, includes, record));
            }
            if (todo.link && !(stop && stop("link"))) {
                log("link", todo.link->reason);
                writeFile(todo.link->output, "output " + std::to_string(++m_count));
                if (during) {
                    during("link");
                }
                EXPECT_TRUE(finishLink(todo, record));
            }
        };
        run();
        EXPECT_TRUE(record.save(recordPath(), m_root));
        return done;
    }

    fs::path m_root;
    std::unique_ptr<ConfigManager> m_config;
    std::unique_ptr<CompilerConfigCatalog> m_catalog;
    std::unique_ptr<Project> m_project;
    BuildSettings m_settings;
    FbcSystem m_system { .name = "win64", .family = FbcSystem::Family::Windows };
    std::map<std::string, std::vector<std::string>> m_includes; ///< What the compiler reports for each source.
    int m_count = 0;
};

// --- what is compiled -------------------------------------------------------

TEST_F(BuildPlanTests, EverythingIsBuiltOnce) {
    EXPECT_EQ(build(), "main.bas: unknown; src/a.bas: unknown; src/b.bas: unknown; link: compiled main.bas");
    EXPECT_EQ(build(), "");
    EXPECT_EQ(build(), "");
    EXPECT_EQ(readFile(at(".fbide/.gitignore")), "*\n");
}

TEST_F(BuildPlanTests, ChangedSource) {
    build();
    write("src/b.bas", "other");
    EXPECT_EQ(build(), "src/b.bas: changed src/b.bas; link: compiled src/b.bas");
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, ChangedInclude) {
    build();
    write("inc/util.bi", "util 2");
    EXPECT_EQ(build(), "main.bas: changed inc/util.bi; link: compiled main.bas");
    write("inc/deep.bi", "deep 2"); // included by an include
    EXPECT_EQ(build(), "main.bas: changed inc/deep.bi; src/a.bas: changed inc/deep.bi; link: compiled main.bas");
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, SameContentAgain) {
    build();
    for (const auto by : { 100s, -200s }) {
        changeTime("inc/deep.bi", by);
        changeTime("src/a.bas", by);
        EXPECT_EQ(build(), "");
    }
    writeInSecret("inc/deep.bi", "DEEP 1"); // only to see that the new time is remembered
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, OlderFileWithOtherContent) {
    build();
    write("inc/util.bi", "util 0");
    changeTime("inc/util.bi", -100000s);
    EXPECT_EQ(build(), "main.bas: changed inc/util.bi; link: compiled main.bas");
}

TEST_F(BuildPlanTests, IncludeIsGone) {
    build();
    fs::remove(at("inc/deep.bi"));
    EXPECT_EQ(build([](const auto&) {}, [](const auto&) { return true; }), "");
    // Compiling failed, or found another file with that name.
    m_includes["main.bas"] = { "inc/util.bi", "deep.bi" };
    write("deep.bi", "deep 3");
    m_includes["src/a.bas"] = {};
    EXPECT_EQ(build(), "main.bas: unknown; src/a.bas: unknown; link: compiled main.bas");
    EXPECT_EQ(build(), "");

    fs::remove(at("deep.bi"));
    fs::create_directory(at("deep.bi"));
    m_includes["main.bas"] = {};
    EXPECT_EQ(build(), "main.bas: missing deep.bi; link: compiled main.bas");
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, ObjectIsGoneOrAnother) {
    build();
    BuildRecord record;
    const auto steps = plan(record).compile;
    ASSERT_EQ(steps.size(), 3U);
    fs::remove(steps[1].object);
    EXPECT_EQ(build(), "src/a.bas: object; link: compiled src/a.bas");
    fs::last_write_time(steps[2].object, fs::last_write_time(steps[2].object) - 1h);
    EXPECT_EQ(build(), "src/b.bas: object; link: compiled src/b.bas");
    fs::copy_file(steps[1].object, steps[0].object, fs::copy_options::overwrite_existing);
    EXPECT_EQ(build(), "main.bas: object; link: compiled main.bas");
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, OtherFlags) {
    build();
    changeSettings([](auto& settings) { settings.targets.front().settings.flags = "-w all"; });
    const std::string all = "main.bas: command; src/a.bas: command; src/b.bas: command; link: compiled main.bas";
    EXPECT_EQ(build(), all);
    EXPECT_EQ(build(), "");
    changeSettings([](auto& settings) { settings.targets.front().settings.flags = ""; });
    EXPECT_EQ(build(), all); // the objects from before were overwritten
    setTemplate(R"("<$fbc>" -mt "<$file>")");
    EXPECT_EQ(build(), all);
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, FlagsChangedBackDuringAnInterruptedBuild) {
    build();
    changeSettings([](auto& settings) { settings.targets.front().settings.flags = "-w all"; });
    EXPECT_EQ(build({}, [](const auto& step) { return step == "src/a.bas"; }), "main.bas: command");
    changeSettings([](auto& settings) { settings.targets.front().settings.flags = ""; });
    EXPECT_EQ(build(), "main.bas: command; src/a.bas: unknown; src/b.bas: unknown; link: compiled main.bas");
}

TEST_F(BuildPlanTests, OtherCompiler) {
    build();
    const std::string all = "main.bas: compiler; src/a.bas: compiler; src/b.bas: compiler; link: compiled main.bas";
    write("fbc.exe", "compiler 1.1");
    EXPECT_EQ(build(), all);
    EXPECT_EQ(build(), "");
    changeTime("fbc.exe", -100s);
    EXPECT_EQ(build(), all);
    fs::remove(at("fbc.exe")); // nothing is known about it
    EXPECT_EQ(build(), all);
    EXPECT_EQ(build(), all);
}

TEST_F(BuildPlanTests, MainFile) {
    build();
    BuildRecord record;
    auto steps = plan(record).compile;
    EXPECT_TRUE(steps[0].command.Contains(" -c -m main "));
    EXPECT_FALSE(steps[1].command.Contains(" -m "));

    m_project->setMainFile(node("src/b.bas"));
    // The order of the objects is another one, too: main file first.
    EXPECT_EQ(build(), "src/b.bas: command; main.bas: command; link: compiled src/b.bas");
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, LibrariesHaveNoMainFile) {
    // fbc puts the code outside of procedures into a function that nobody calls then.
    for (const auto type : { BuildSettings::OutputType::DynamicLibrary, BuildSettings::OutputType::StaticLibrary }) {
        changeSettings([&](auto& settings) { settings.type = type; });
        BuildRecord record;
        const auto todo = plan(record);
        const wxString option = type == BuildSettings::OutputType::DynamicLibrary ? " -dll " : " -lib ";
        EXPECT_TRUE(todo.link->command.Contains(option));
        for (const auto& step : todo.compile) {
            EXPECT_FALSE(step.command.Contains(" -m ")) << step.command;
            EXPECT_FALSE(step.command.Contains(option)) << step.command; // would take the place of -c
        }
    }
}

// --- files that change during the build -------------------------------------

TEST_F(BuildPlanTests, SourceChangesWhileItIsCompiled) {
    const auto change = [this](const std::string& name) {
        if (name == "src/b.bas") {
            write("src/b.bas", "new");
        }
    };
    build(change);
    EXPECT_EQ(build(), "src/b.bas: unknown; link: compiled src/b.bas");
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, KnownIncludeChangesDuringTheBuild) {
    build();
    write("inc/deep.bi", "deep 2");
    // main.bas is done with 2, and src/a.bas may have got 2 or 3.
    build([this](const std::string& name) {
        if (name == "src/a.bas") {
            write("inc/deep.bi", "deep 3");
        }
    });
    EXPECT_EQ(build(), "main.bas: changed inc/deep.bi; src/a.bas: unknown; link: compiled main.bas");
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, IncludeGetsAnOlderTimeDuringTheBuild) {
    build();
    write("inc/util.bi", "util 2");
    build([this](const std::string& name) {
        if (name == "main.bas") {
            write("inc/util.bi", "util 3");
            changeTime("inc/util.bi", -1000s);
        }
    });
    EXPECT_EQ(build(), "main.bas: unknown; link: compiled main.bas");
}

TEST_F(BuildPlanTests, NewIncludeChangesDuringTheBuild) {
    build([this](const std::string& name) {
        if (name == "main.bas") {
            write("inc/deep.bi", "deep 2"); // nobody knew before that it is included
        }
    });
    EXPECT_EQ(build(), "main.bas: unknown; src/a.bas: unknown; link: compiled main.bas");
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, IncludeIsDeletedDuringTheBuild) {
    build([this](const std::string& name) {
        if (name == "main.bas") {
            fs::remove(at("inc/util.bi"));
        }
    });
    EXPECT_EQ(build(), "main.bas: unknown; link: compiled main.bas");
}

TEST_F(BuildPlanTests, SavedDuringTheBuildWithTheSameContent) {
    build();
    write("inc/util.bi", "util 2");
    // The compiler may have read an empty file, as saving starts with that.
    build([this](const auto&) { write("inc/util.bi", "util 2"); });
    EXPECT_EQ(build(), "main.bas: unknown; link: compiled main.bas");
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, OtherContentOnlyWhileItIsCompiled) {
    build();
    for (const auto* path : { "src/a.bas", "inc/deep.bi" }) {
        const auto before = readFile(at(path));
        write("src/a.bas", "source of src/a.bas, version " + std::string(path));
        const auto now = path == std::string("src/a.bas") ? readFile(at(path)) : before;
        build([&](const std::string& name) {
            if (name == "src/a.bas") {
                write(path, "other");
                write(path, now);
            }
        });
        EXPECT_EQ(build(), "src/a.bas: unknown; link: compiled src/a.bas") << path;
        EXPECT_EQ(build(), "");
    }
}

TEST_F(BuildPlanTests, FileSavedRightBeforeTheBuildIsOlder) {
    for (int count = 0; count < 5; count++) {
        BuildRecord record;
        write("inc/util.bi", "util " + std::to_string(count));
        const auto todo = plan(record);
        EXPECT_GT(todo.started, FileState::of(at("inc/util.bi")).time);
    }
}

TEST_F(BuildPlanTests, TimeInTheFuture) {
    changeTime("inc/util.bi", 10000s);
    changeTime("src/b.bas", 10000s);
    build();
    // A time that is not over yet proves nothing. The next build knows the file from the start.
    EXPECT_EQ(build(), "main.bas: unknown; link: compiled main.bas");
    EXPECT_EQ(build(), "");
    writeInSecret("inc/util.bi", "UTIL 1");
    writeInSecret("src/b.bas", "Source of src/b.bas");
    EXPECT_EQ(build(), "main.bas: changed inc/util.bi; src/b.bas: changed src/b.bas; link: compiled main.bas");
}

TEST_F(BuildPlanTests, ChangeWithinTheUnitOfTime) {
    // On a file system that counts in long steps, a file can change twice with one time.
    build();
    write("inc/util.bi", "util 2");
    changeTime("inc/util.bi", 2s); // not over when the build starts
    EXPECT_EQ(build(), "main.bas: changed inc/util.bi; link: compiled main.bas");
    EXPECT_EQ(build(), "");
    writeInSecret("inc/util.bi", "util 3");
    EXPECT_EQ(build([this](const auto& name) {
        if (name == "main.bas") {
            writeInSecret("inc/util.bi", "util 4");
        }
    }),
        "main.bas: changed inc/util.bi; link: compiled main.bas");
    writeInSecret("inc/util.bi", "util 3");
    EXPECT_EQ(build(), "main.bas: unknown; link: compiled main.bas");
}

// --- builds that are not completed ------------------------------------------

TEST_F(BuildPlanTests, InterruptedBuildGoesOn) {
    build({}, [](const auto& step) { return step == "src/b.bas"; });
    EXPECT_EQ(build(), "src/b.bas: unknown; link: compiled src/b.bas");
    write("src/a.bas", "2");
    build({}, [](const auto& step) { return step == "link"; });
    EXPECT_EQ(build(), "link: unknown"); // although the program from before is still there
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, CrashLosesTheRecordOfTheBuildOnly) {
    build();
    const auto old = readFile(recordPath());
    write("inc/util.bi", "util 2");
    build();
    write("inc/util.bi", "util 1"); // what the old record says
    writeFile(recordPath(), old);
    EXPECT_EQ(build(), "main.bas: object; link: compiled main.bas");
}

TEST_F(BuildPlanTests, FailedCompileWithAnIncludeOfOthers) {
    build();
    write("inc/deep.bi", "deep 2");
    // src/a.bas fails. The record has the new content for main.bas now, which must not count for it.
    build({}, [](const auto& step) { return step == "src/a.bas"; });
    EXPECT_EQ(build(), "src/a.bas: unknown; link: compiled src/a.bas");
}

TEST_F(BuildPlanTests, NothingWasMade) {
    build();
    write("src/b.bas", "2");
    auto record = BuildRecord::load(recordPath(), m_root);
    auto todo = plan(record);
    // The object from before is still there.
    EXPECT_FALSE(finishCompile(todo, todo.compile.at(0), {}, record));
    fs::remove(todo.compile[0].object);
    EXPECT_FALSE(finishCompile(todo, todo.compile[0], {}, record));
    fs::remove(todo.link->output);
    EXPECT_FALSE(finishLink(todo, record));
    writeFile(todo.link->output, "mine"); // fbc wrote to another place, and this is a file of the user
    fs::last_write_time(todo.link->output, fs::last_write_time(m_project->getBuildFolder() / "started") - 1s);
    EXPECT_FALSE(finishLink(todo, record));
    EXPECT_EQ(record.output->command, 0U); // links again
    EXPECT_EQ(record.modules.size(), 2U);
}

// --- files of the project ---------------------------------------------------

TEST_F(BuildPlanTests, RemovedModuleIsNotLinked) {
    build();
    const auto name = "b-" + node("src/b.bas")->id.string() + ".o";
    const auto command = [&] {
        BuildRecord record;
        return plan(record).link->command;
    };
    EXPECT_TRUE(command().Contains(name));
    m_project->setExcluded(node("src/b.bas"), true);
    EXPECT_FALSE(command().Contains(name));
    EXPECT_EQ(build(), "link: command");
    EXPECT_EQ(build(), "");
    m_project->setExcluded(node("src/b.bas"), false);
    EXPECT_EQ(build(), "src/b.bas: unknown; link: compiled src/b.bas");
}

TEST_F(BuildPlanTests, RenamedAndMovedModule) {
    build();
    ASSERT_TRUE(m_project->renameNode(node("src/b.bas"), "c.bas").has_value());
    EXPECT_EQ(build(), "src/c.bas: command; link: compiled src/c.bas");
    ASSERT_TRUE(m_project->moveNode(node("src/c.bas"), m_project->getRoot()).has_value());
    EXPECT_EQ(build(), "c.bas: command; link: compiled c.bas");
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, SameNameInDifferentFolders) {
    add("src/main.bas");
    add("src/net/a.bas");
    BuildRecord record;
    const auto todo = plan(record);
    std::set<wxString> objects;
    for (const auto& step : todo.compile) {
        EXPECT_EQ(step.object.parent_path(), m_project->getBuildFolder() / "obj");
        objects.insert(toWxString(step.object).Lower());
        EXPECT_EQ(step.command.Contains(" -m "), step.source == at("main.bas"));
    }
    EXPECT_EQ(objects.size(), 5U);
}

TEST_F(BuildPlanTests, NamesWithSpecialCharacters) {
    const std::string name = "sp ace/\xC3\xBC #1=[x] ;'%$.bas";
    const std::string include = " \xC3\xA9 = [y]#.bi";
    add(name);
    write(include, "1");
    m_includes[name] = { include, "inc/util.bi" };
    build();
    EXPECT_EQ(build(), "");
    write(include, "2");
    EXPECT_EQ(build(), name + ": changed " + include + "; link: compiled " + name);
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, IncludeOutsideOfTheProject) {
    const auto outside = m_root.parent_path() / (m_root.filename().string() + "-outside.bi");
    writeFile(outside, "1");
    m_includes["src/b.bas"] = { toUtf8(outside) }; // absolute
    build();
    EXPECT_EQ(build(), "");
    writeFile(outside, "2");
    EXPECT_EQ(build(), "src/b.bas: changed " + toUtf8(outside) + "; link: compiled src/b.bas");
    fs::remove(outside);
}

TEST_F(BuildPlanTests, NamesThatTheCompilerCannotRead) {
    EXPECT_EQ(describe().unreadable, "");
#ifdef __WXMSW__
    add("\xE6\x97\xA5\xE6\x9C\xAC.bas");
    EXPECT_FALSE(describe().unreadable.empty());
#endif
}

TEST_F(BuildPlanTests, ProjectGoneWhilePlanning) {
    build();
    writeFile(at("src/b.bas"), "2");
    auto request = describe();
    m_project.reset();
    auto record = BuildRecord::load(request.buildFolder / BuildRecord::kFileName, m_root);
    const auto plan = planBuild(std::move(request), record, false);
    ASSERT_EQ(plan.compile.size(), 1U);
    EXPECT_EQ(shortName(plan.compile.front().source, m_root), "src/b.bas");
}

TEST_F(BuildPlanTests, StoppedWhilePlanning) {
    BuildRecord record;
    EXPECT_FALSE(plan(record).compile.empty());
    EXPECT_TRUE(planBuild(describe(), record, true).compile.empty());
}

// --- linking ----------------------------------------------------------------

TEST_F(BuildPlanTests, OutputIsGoneOrAnother) {
    build();
    fs::remove(at("bin/app.exe"));
    EXPECT_EQ(build(), "link: output");
    write("bin/app.exe", "from somewhere else");
    EXPECT_EQ(build(), "link: output");
    changeTime("bin/app.exe", -100s);
    EXPECT_EQ(build(), "link: output");
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, OtherOutput) {
    build();
    changeSettings([](auto& settings) { settings.targets.front().settings.name = "other"; });
    EXPECT_EQ(build(), "link: command"); // the objects don't depend on it
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, TargetsWithTheSameOutput) {
    BuildTarget release { .id = m_settings.makeTargetId(), .name = "Release", .settings = m_settings.targets.front().settings };
    release.settings.flags = "-O 2";
    changeSettings([&](auto& settings) { settings.targets.push_back(release); });
    const auto choose = [&](const BuildTarget::Id target) { m_project->setOptions({ .target = target }); };
    build();
    choose(release.id);
    EXPECT_EQ(build(), "main.bas: unknown; src/a.bas: unknown; src/b.bas: unknown; link: compiled main.bas");
    EXPECT_EQ(build(), "");
    // Each has objects of its own, but the program is that of the other one now.
    choose({});
    EXPECT_EQ(build(), "link: output");
    EXPECT_EQ(build(), "");
    choose(release.id);
    EXPECT_EQ(build(), "link: output");
}

TEST_F(BuildPlanTests, CleanIsForTheChosenTarget) {
    const BuildTarget release { .id = m_settings.makeTargetId(), .name = "Release", .settings = { .output = "release" } };
    changeSettings([&](auto& settings) { settings.targets.push_back(release); });
    build();
    m_project->setOptions({ .target = release.id });
    build();
    std::ignore = clean();
    EXPECT_FALSE(fs::exists(at("release/app.exe")));
    EXPECT_TRUE(fs::exists(at("bin/app.exe")));
    m_project->setOptions({});
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, ImportLibraryOfADynamicLibrary) {
    changeSettings([](auto& settings) { settings.type = BuildSettings::OutputType::DynamicLibrary; });
    const auto link = [this](const std::string& name) {
        if (name == "link") {
            write("bin/libapp.dll.a", "import");
        }
    };
    build(link);
    EXPECT_EQ(build(link), "");
    fs::remove(at("bin/libapp.dll.a"));
    EXPECT_EQ(build(link), "link: output");
    EXPECT_EQ(build(link), "");
}

TEST_F(BuildPlanTests, LibraryInALibraryFolder) {
    build();
    write("lib/libengine.a", "1");
    write("lib/readme.txt", "1");
    EXPECT_EQ(build(), "link: library lib");
    EXPECT_EQ(build(), "");
    write("lib/readme.txt", "2");
    EXPECT_EQ(build(), "");
    write("lib/libengine.a", "2");
    EXPECT_EQ(build(), "link: library lib");
    changeTime("lib/libengine.a", -100s);
    EXPECT_EQ(build(), "link: library lib");
    fs::remove(at("lib/libengine.a"));
    EXPECT_EQ(build(), "link: library lib");
    write("engine.dll", "1"); // fbc looks in the project root, too
    EXPECT_EQ(build(), "link: libraryInRoot");
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, LibraryChangesWhileLinking) {
    write("lib/libengine.a", "1");
    build([this](const std::string& name) {
        if (name == "link") {
            write("lib/libengine.a", "2");
        }
    });
    EXPECT_EQ(build(), "link: library lib");
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, LibraryWithATimeInTheFuture) {
    write("lib/libengine.a", "1");
    changeTime("lib/libengine.a", 10000s);
    build();
    EXPECT_EQ(build(), "link: library lib"); // it could have changed without a trace
    EXPECT_EQ(build(), "link: library lib");
    changeTime("lib/libengine.a", -20000s);
    EXPECT_EQ(build(), "link: library lib");
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, OutputIsNoLibraryOfItself) {
    changeSettings([](auto& settings) {
        settings.type = BuildSettings::OutputType::DynamicLibrary;
        settings.targets.front().settings.output = "lib";
    });
    const auto link = [this](const std::string& name) {
        if (name == "link") {
            write("lib/libapp.dll.a", "import");
        }
    };
    build(link);
    EXPECT_EQ(build(link), "");
}

TEST_F(BuildPlanTests, LibraryFolderAndFileInTheTemplate) {
    setTemplate(R"("<$fbc>" -p "other lib" "<$file>" extra.o)");
    write("other lib/libz.a", "1");
    write("extra.o", "1");
    build();
    EXPECT_EQ(build(), "");
    write("other lib/libz.a", "2");
    EXPECT_EQ(build(), "link: library other lib");
    write("extra.o", "2");
    EXPECT_EQ(build(), "link: library extra.o");
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, FilesInTheFlagsAreOnlyLinked) {
    write("engine/libengine.a", "1");
    changeSettings([](auto& settings) { settings.targets.front().settings.flags = "engine/libengine.a -w all -g"; });
    BuildRecord record;
    const auto todo = plan(record);
    EXPECT_TRUE(todo.link->command.Contains("engine/libengine.a -w all -g"));
    for (const auto& step : todo.compile) {
        EXPECT_FALSE(step.command.Contains("engine")) << step.command;
        EXPECT_TRUE(step.command.Contains("-w all -g")) << step.command;
    }
    build();
    EXPECT_EQ(build(), "");
    write("engine/libengine.a", "2");
    EXPECT_EQ(build(), "link: library engine/libengine.a");
}

// --- the record -------------------------------------------------------------

TEST_F(BuildPlanTests, RecordSurvivesSaveAndLoad) {
    write("lib/libengine.a", "1");
    build();
    const auto record = BuildRecord::load(recordPath(), m_root);
    EXPECT_EQ(record.modules.size(), 3U);
    EXPECT_EQ(record.files.size(), 5U);
    EXPECT_TRUE(record.output);
    const auto copy = at("copy.txt");
    ASSERT_TRUE(record.save(copy, m_root));
    EXPECT_EQ(BuildRecord::load(copy, m_root), record);
    EXPECT_EQ(readFile(copy), readFile(recordPath()));
}

TEST_F(BuildPlanTests, DamagedRecordIsNotUsed) {
    build();
    const auto text = readFile(recordPath());
    for (std::size_t length = 0; length < text.size() - 1; length += 7) {
        writeFile(recordPath(), std::string_view(text).substr(0, length));
        ASSERT_EQ(BuildRecord::load(recordPath(), m_root), BuildRecord {}) << length;
    }
    const auto replaced = [&](const std::string_view from, const std::string_view to) {
        auto other = text;
        other.replace(other.find(from), from.size(), to);
        writeFile(recordPath(), other);
        return BuildRecord::load(recordPath(), m_root);
    };
    EXPECT_EQ(replaced("record 1", "record 2"), BuildRecord {});
    EXPECT_EQ(replaced("\nmodule ", "\nunknown "), BuildRecord {});
    EXPECT_EQ(replaced("\nfile ", "\nfile x"), BuildRecord {});
    EXPECT_EQ(replaced("\nfile ", "\ncompiler 1 2\nmodule zz 1 1 1 1 99\nfile "), BuildRecord {});
    fs::remove(recordPath());
    EXPECT_EQ(BuildRecord::load(recordPath(), m_root), BuildRecord {});
    build();
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, RecordFollowsAMovedProject) {
    // Paths are relative, and copying keeps the time of a file on Windows.
    build();
    const auto record = BuildRecord::load(recordPath(), m_root / "elsewhere");
    for (const auto& file : record.files) {
        EXPECT_TRUE(fs::exists(at(shortName(file.path, m_root / "elsewhere")))) << file.path;
    }
}

// --- clean, and compiling one file ------------------------------------------

TEST_F(BuildPlanTests, CleanDeletesWhatABuildHasMade) {
    changeSettings([](auto& settings) { settings.type = BuildSettings::OutputType::DynamicLibrary; });
    const auto output = m_project->getOutputPath(m_system);
    const auto library = m_project->getImportLibraryPath(m_system);
    build([&](const std::string& name) {
        if (name == "link") {
            writeFile(library, "import");
        }
    });
    write("bin/other.txt", "");
    write(".fbide/session.ini", "");
    ASSERT_TRUE(fs::exists(output) && fs::exists(library));
    const auto result = clean();
    EXPECT_TRUE(result.failed.empty() && result.kept.empty());
    EXPECT_FALSE(fs::exists(output) || fs::exists(library) || fs::exists(m_project->getBuildFolder()));
    EXPECT_TRUE(fs::exists(at("bin/other.txt")) && fs::exists(at(".fbide/session.ini")) && fs::exists(at("main.bas")));
    std::ignore = clean(); // nothing there
}

TEST_F(BuildPlanTests, CleanKeepsWhatIsNotOurs) {
    // The project comes from someone else, and its output is a file of the user.
    changeSettings([](auto& settings) { settings.targets.front().settings.output = "../documents"; });
    const auto output = m_project->getOutputPath(m_system);
    writeFile(output, "mine");
    EXPECT_EQ(clean().kept, output);
    EXPECT_EQ(readFile(output), "mine");

    build(); // replaces it, which no build can avoid
    writeFile(output, "mine again");
    EXPECT_EQ(clean().kept, output);
    EXPECT_EQ(readFile(output), "mine again");
    EXPECT_FALSE(fs::exists(m_project->getBuildFolder()));
    fs::remove(output);

    // A folder with that name.
    fs::create_directories(output / "content");
    std::ignore = clean();
    EXPECT_TRUE(fs::exists(output / "content"));
    fs::remove_all(output.parent_path());
}

TEST_F(BuildPlanTests, CleanKeepsOtherFilesInTheBuildFolder) {
    build();
    writeFile(m_project->getBuildFolder() / "notes.txt", "");
    std::ignore = clean();
    EXPECT_TRUE(fs::exists(m_project->getBuildFolder() / "notes.txt"));
    EXPECT_FALSE(fs::exists(recordPath()));
}

TEST_F(BuildPlanTests, CleanAfterAFailedLink) {
    build();
    write("src/b.bas", "other");
    build({}, [](const auto& step) { return step == "link"; });
    std::ignore = clean();
    EXPECT_FALSE(fs::exists(m_project->getOutputPath(m_system))); // the one from before
}

TEST_F(BuildPlanTests, CleanAfterABuildInOneCall) {
    build();
    const auto modules = m_project->getModules();
    auto job = CompileJob::forProject(*m_project, modules, modules[0], m_system);
    const auto output = m_project->getOutputPath(m_system);
    job.started = startOneCall(job.buildFolder);
    writeFile(output, "made in one call");
    EXPECT_TRUE(recordOutput(job));
    EXPECT_EQ(build(), "link: unknown"); // the objects are still good
    job.started = startOneCall(job.buildFolder);
    writeFile(output, "made in one call");
    EXPECT_TRUE(recordOutput(job));
    EXPECT_TRUE(clean().kept.empty());
    EXPECT_FALSE(fs::exists(output));
}

TEST_F(BuildPlanTests, CleanKeepsWhatTheCompilerDidNotMake) {
    // fbc succeeds, but writes to another place. There are files of the user with the names of ours.
    changeSettings([](auto& settings) { settings.type = BuildSettings::OutputType::DynamicLibrary; });
    const auto output = m_project->getOutputPath(m_system);
    const auto library = m_project->getImportLibraryPath(m_system);
    const auto writeMine = [&] {
        for (const auto& path : { output, library }) {
            writeFile(path, "mine");
            fs::last_write_time(path, fs::last_write_time(path) - 1h);
        }
    };
    writeMine();
    const auto modules = m_project->getModules();
    auto job = CompileJob::forProject(*m_project, modules, modules[0], m_system);
    job.started = startOneCall(job.buildFolder);
    EXPECT_FALSE(recordOutput(job));
    EXPECT_EQ(clean().kept, output);
    EXPECT_TRUE(fs::exists(output) && fs::exists(library));

    build(); // makes the output, but not the import library
    EXPECT_EQ(clean().kept, library);
    EXPECT_FALSE(fs::exists(output));
    job.started = startOneCall(job.buildFolder);
    writeFile(output, "made");
    EXPECT_TRUE(recordOutput(job));
    EXPECT_EQ(clean().kept, library);
    EXPECT_FALSE(fs::exists(output));
}

#ifdef __WXMSW__
TEST_F(BuildPlanTests, CleanWhileTheProgramRuns) {
    build();
    const auto output = m_project->getOutputPath(m_system);
    {
        const wxFile open(toWxString(output)); // can't be deleted then
        EXPECT_EQ(clean().failed, output);
    }
    EXPECT_TRUE(fs::exists(recordPath()));
    EXPECT_TRUE(clean().failed.empty());
    EXPECT_FALSE(fs::exists(output));
}
#endif

TEST_F(BuildPlanTests, CheckCompilesLikeABuild) {
    build();
    const auto before = readFile(recordPath());
    const auto* main = node("main.bas");
    const auto command = [&](const char* name) {
        return makeCheck(*m_project, *node(name), main, m_system).command.build(m_project->getCompilerConfig(nullptr), *m_config);
    };
    EXPECT_TRUE(command("main.bas").Contains("-c -m main ")) << command("main.bas");
    EXPECT_FALSE(command("src/a.bas").Contains(" -m "));
    EXPECT_TRUE(command("src/a.bas").Contains("check.o") && !command("src/a.bas").Contains("-showincludes"));
    EXPECT_TRUE(makeCheck(*m_project, *main, main, m_system).output.empty());
    EXPECT_EQ(readFile(recordPath()), before);
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, OneBuildAtATime) {
    const auto folder = m_project->getBuildFolder();
    auto lock = lockBuildFolder(folder);
    ASSERT_NE(lock, nullptr);
    EXPECT_NE(lockBuildFolder(folder / "other"), nullptr);
#ifdef __WXMSW__ // elsewhere it needs another process
    EXPECT_EQ(lockBuildFolder(folder), nullptr);
#endif
    lock.reset();
    EXPECT_NE(lockBuildFolder(folder), nullptr);
}

TEST_F(BuildPlanTests, ResourceScripts) {
    build();
    write("res/app.ico", "icon 1");
    auto* script = add("res/app.RC");
    write("res/app.RC", "A ICON res/app.ico");
    EXPECT_EQ(build(), "res/app.RC: unknown; link: compiled res/app.RC");
    EXPECT_EQ(build(), "");
    write("res/app.ico", "icon 2");
    EXPECT_EQ(build(), "res/app.RC: changed res/app.ico; link: compiled res/app.RC");
    changeTime("res/app.ico", 100s);
    EXPECT_EQ(build(), "");
    fs::remove(at("res/app.ico"));
    EXPECT_EQ(build(), "res/app.RC: missing res/app.ico; link: compiled res/app.RC");

    // It is the last object, and compiled without what is for sources only.
    BuildRecord none;
    const auto all = plan(none);
    EXPECT_FALSE(all.compile.back().command.Contains("-showincludes"));
    EXPECT_TRUE(all.link->command.Matches("*b-*.o*app-*.o*"));

    script->excluded = true;
    EXPECT_EQ(build(), "link: command");
    script->excluded = false;
    m_project->setExcluded(script->parent, true);
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, ResourceScriptsAreForWindows) {
    add("app.rc");
    const auto command = [&] {
        const auto modules = m_project->getModules();
        const auto job = CompileJob::forProject(*m_project, modules, m_project->getMainFile(modules), m_system);
        return job.command.build(m_project->getCompilerConfig(nullptr), *m_config);
    };
    EXPECT_TRUE(command().EndsWith("app.rc\"") || command().EndsWith("app.rc")) << command();
    m_system = { .name = "linux-x86_64", .family = FbcSystem::Family::Linux };
    EXPECT_FALSE(command().Contains("app.rc")) << command();
    EXPECT_EQ(build().find("app.rc"), std::string::npos);
}

TEST_F(BuildPlanTests, OtherCommands) {
    changeSettings([](auto& settings) { settings.targets.front().settings.before = "one"; settings.targets.front().settings.after = "one"; });
    build();
    EXPECT_EQ(build(), "");
    changeSettings([](auto& settings) { settings.targets.front().settings.before = "two"; });
    EXPECT_EQ(build(), "");
    changeSettings([](auto& settings) { settings.targets.front().settings.after = "two"; });
    EXPECT_EQ(build(), "link: command"); // the command hasn't seen the output yet
    EXPECT_EQ(build(), "");
}

TEST_F(BuildPlanTests, ReasonsHaveATextInTheLocale) {
    wxFFileInputStream in(FBIDE_TEST_DATA_DIR "../../resources/ide/locales/en.ini");
    const wxFileConfig locale(in, wxConvUTF8);
    for (const auto* key : { "unknown", "compiler", "command", "object", "changed", "missing", "output", "library", "libraryInRoot" }) {
        EXPECT_TRUE(locale.HasEntry(wxString("/project/build/reasons/") + key)) << key;
    }
}

// --- with a real compiler ---------------------------------------------------

/// Needs the path of fbc in the environment variable FBIDE_TEST_FBC.
class BuildPlanFbcTests : public BuildPlanTests {
protected:
    void SetUp() override {
        wxString fbc;
        if (!wxGetEnv("FBIDE_TEST_FBC", &fbc)) {
            GTEST_SKIP() << "FBIDE_TEST_FBC is not set";
        }
        BuildPlanTests::SetUp();
        m_config->config()["compiler"]["path"] = fbc;
        m_catalog->reload();
        m_system = kHost;

        write("inc/deep.bi", "#define LEVEL 1\n");
        write("inc/util.bi", "#include \"deep.bi\"\ndeclare function add_one(byval n as integer) as integer\n");
        write("main.bas", "#include \"inc/util.bi\"\nprint \"main\"; add_one(LEVEL)\n");
        write("src/a.bas", "#include \"../inc/util.bi\"\nfunction add_one(byval n as integer) as integer export\nreturn n + 1\nend function\nprint \"a\"\n");
        write("src/b.bas", "print \"b\"\n");
        changeSettings([](auto& settings) { settings.targets.front().settings.output = "bin folder"; settings.targets.front().settings.name = "my app"; });
        fs::create_directories(at("bin folder"));
    }

    /// The output of `command`, with '|' between the lines.
    [[nodiscard]] auto run(const wxString& command) const -> std::string {
        wxExecuteEnv env;
        env.cwd = toWxString(m_root);
        wxArrayString output;
        wxArrayString errors;
        const auto code = wxExecute(command, output, errors, wxEXEC_SYNC | wxEXEC_NOEVENTS, &env);
        m_output = output;
        std::string text = code == 0 ? "" : "exit " + std::to_string(code) + ": ";
        for (const auto* lines : { &output, &errors }) {
            for (const auto& line : *lines) {
                text += line.utf8_string() + "|";
            }
        }
        return text;
    }

    [[nodiscard]] auto runProgram() const -> std::string { return run("\"" + toWxString(m_project->getOutputPath(m_system)) + "\""); }

    /// Build in steps, and return the names of what was compiled and linked.
    [[nodiscard]] auto buildInSteps() const -> std::string {
        auto record = BuildRecord::load(recordPath(), m_root);
        auto todo = plan(record);
        std::string done;
        for (const auto& step : todo.compile) {
            const auto name = shortName(step.source, m_root);
            const auto result = run(step.command);
            EXPECT_FALSE(result.starts_with("exit")) << step.command << "\n"
                                                     << result;
            const auto includes = parseFbcIncludes(m_output, todo.directory, step.source);
            const auto files = step.isResource ? findResourceFiles(step.source, todo.directory) : includes.files;
            EXPECT_TRUE(finishCompile(todo, step, files, record)) << step.command;
            done += name + " ";
        }
        if (todo.link) {
            const auto result = run(todo.link->command);
            EXPECT_FALSE(result.starts_with("exit")) << todo.link->command << "\n"
                                                     << result;
            EXPECT_TRUE(finishLink(todo, record));
            done += "link";
        }
        EXPECT_TRUE(record.save(recordPath(), m_root));
        return done;
    }

    [[nodiscard]] auto buildInOneCall() const -> std::string {
        const auto modules = m_project->getModules();
        const auto job = CompileJob::forProject(*m_project, modules, m_project->getMainFile(modules), m_system);
        return run(job.command.build(m_project->getCompilerConfig(nullptr), *m_config));
    }

    mutable wxArrayString m_output;
#ifdef __WXMSW__
    static inline const FbcSystem kHost { .name = "win64", .family = FbcSystem::Family::Windows };
#elifdef __WXMAC__
    static inline const FbcSystem kHost { .name = "darwin", .family = FbcSystem::Family::MacOS };
#else
    static inline const FbcSystem kHost { .name = "linux", .family = FbcSystem::Family::Linux };
#endif
};

TEST_F(BuildPlanFbcTests, Program) {
    EXPECT_EQ(buildInOneCall(), "");
    const auto expected = runProgram();
    EXPECT_NE(expected.find("main 2|"), std::string::npos) << expected;

    fs::remove(m_project->getOutputPath(m_system));
    EXPECT_EQ(buildInSteps(), "main.bas src/a.bas src/b.bas link");
    EXPECT_EQ(runProgram(), expected);
    EXPECT_EQ(buildInSteps(), "");

    write("inc/deep.bi", "#define LEVEL 5\n");
    EXPECT_EQ(buildInSteps(), "main.bas src/a.bas link");
    EXPECT_NE(runProgram().find("main 6|"), std::string::npos);
    EXPECT_EQ(buildInSteps(), "");
}

#ifdef __WXMSW__
TEST_F(BuildPlanFbcTests, ResourceScript) {
    const auto countIcons = [&] {
        auto* program = ::LoadLibraryExW(m_project->getOutputPath(m_system).c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE);
        std::size_t count = 0;
        const auto add = [](HMODULE, LPCWSTR, LPWSTR, const LONG_PTR data) -> BOOL {
            ++*reinterpret_cast<std::size_t*>(data);
            return TRUE;
        };
        ::EnumResourceNamesW(program, MAKEINTRESOURCEW(14), add, reinterpret_cast<LONG_PTR>(&count)); // RT_GROUP_ICON
        ::FreeLibrary(program);
        return count;
    };
    fs::copy_file(FBIDE_TEST_DATA_DIR "../../resources/images/fbide.ico", at("app.ico"));
    add("res/app.rc");
    write("res/app.rc", "#include \"res/more.rc2\"\r\nA ICON app.ico\r\n");
    write("res/more.rc2", "B ICON \"app.ico\"\r\n");
    EXPECT_EQ(buildInSteps(), "main.bas src/a.bas src/b.bas res/app.rc link");
    EXPECT_EQ(countIcons(), 2U);
    EXPECT_EQ(buildInSteps(), "");

    write("res/more.rc2", "\r\n");
    EXPECT_EQ(buildInSteps(), "res/app.rc link");
    EXPECT_EQ(countIcons(), 1U);

    write("res/more.rc2", "B ICON app.ico\r\nC ICON app.ico\r\n");
    EXPECT_EQ(buildInOneCall(), "");
    EXPECT_EQ(countIcons(), 3U);
}
#endif

TEST_F(BuildPlanFbcTests, NamesWithSpacesAndOtherLetters) {
    const std::string name = "sp ace/\xC3\xBC (1).test.bas";
    add(name);
#ifdef __WXMSW__
    const std::string_view include = "\xE9 1.bi"; // fbc takes it as text in the code page of the system
#else
    const std::string_view include = "\xC3\xA9 1.bi";
#endif
    write(name, "#include \"" + std::string(include) + "\"\nprint \"special\"; N\n");
    write("sp ace/\xC3\xA9 1.bi", "#define N 1\n");
    m_project->setMainFile(node(name));
    write("main.bas", "\n");
    EXPECT_NE(buildInSteps(), "");
    EXPECT_NE(runProgram().find("special 1|"), std::string::npos);
    EXPECT_EQ(buildInSteps(), "");
    write("sp ace/\xC3\xA9 1.bi", "#define N 2\n");
    EXPECT_EQ(buildInSteps(), name + " link");
    EXPECT_NE(runProgram().find("special 2|"), std::string::npos);
}

TEST_F(BuildPlanFbcTests, Libraries) {
    write("main.bas", "print \"init\"\n");
    write("user.bas", "declare function add_one(byval n as integer) as integer\nprint add_one(41)\n");
    const auto& fbc = m_project->getCompilerConfig(nullptr).path;
    const auto use = [&] { // from the folder of the library, to find a dynamic one
        const auto result = run("\"" + toWxString(fbc) + "\" user.bas -p \"bin folder\" -l engine -x \"bin folder/user.exe\"");
        return result + run("\"" + toWxString(at("bin folder/user.exe")) + "\"");
    };
    for (const auto type : { BuildSettings::OutputType::StaticLibrary, BuildSettings::OutputType::DynamicLibrary }) {
        changeSettings([&](auto& settings) { settings.type = type; settings.targets.front().settings.name = "engine"; });
        EXPECT_EQ(buildInOneCall(), "");
        const auto expected = use();
        EXPECT_NE(expected.find(" 42|"), std::string::npos) << expected;
        fs::remove_all(at("bin folder"));
        fs::create_directory(at("bin folder"));
        EXPECT_NE(buildInSteps(), "");
        EXPECT_EQ(use(), expected);
        fs::remove(at("bin folder/user.exe"));
        EXPECT_EQ(buildInSteps(), "");
    }
}

TEST_F(BuildPlanFbcTests, ErrorLeavesTheModuleOut) {
    EXPECT_NE(buildInSteps(), "");
    write("src/b.bas", "print nope\n");
    auto record = BuildRecord::load(recordPath(), m_root);
    auto todo = plan(record);
    ASSERT_EQ(todo.compile.size(), 1U);
    EXPECT_TRUE(run(todo.compile[0].command).starts_with("exit 1: "));
    ASSERT_TRUE(record.save(recordPath(), m_root));
    write("src/b.bas", "print \"b\"\n"); // the old object is still there
    EXPECT_EQ(buildInSteps(), "src/b.bas link");
}

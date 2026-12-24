//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <fstream>
#include <gtest/gtest.h>
#include "compiler/BuildCommands.hpp"
#include "compiler/BuildTask.hpp"
#include "compiler/CompilerConfigCatalog.hpp"
#include "compiler/MakeCommand.hpp"
#include "config/ConfigManager.hpp"
#include "config/Value.hpp"
#include "document/Document.hpp"
#include "document/DocumentPath.hpp"
#include "workspace/Project.hpp"
#include "workspace/templates/NewProject.hpp"

using namespace fbide;
namespace fs = std::filesystem;
using Kind = NewProject::Error::Kind;
using Method = BuildSettings::Method;
using OptionType = ProjectTemplate::Option::Type;
using Texts = std::vector<wxString>;

/// `ide` is the installed folder of FBIde, `user` the one for the data of the user, and `work` where
/// projects are created.
class NewProjectTests : public testing::Test {
protected:
    void SetUp() override {
        const wxLogNull quiet; // most of the configuration is missing
        const auto name = wxFileName::CreateTempFileName("fbide_new_test");
        wxRemoveFile(name);
        m_dir = fs::canonical(toFsPath(name).parent_path()) / toFsPath(name).filename();
        write("ide/config.ini", "version=0.5.0\n");
        write("ide/READONLY", "");
        makeConfig();
    }

    void TearDown() override {
        std::error_code ec;
        fs::remove_all(m_dir, ec);
    }

    void makeConfig() {
        const wxLogNull quiet;
        m_catalog.reset();
        m_config = std::make_unique<ConfigManager>(
            toWxString(m_dir / "ide"), toWxString(m_dir / "ide"), "config.ini", toWxString(m_dir / "user")
        );
        m_catalog = std::make_unique<CompilerConfigCatalog>(*m_config);
        m_catalog->reload();
    }

    void write(const std::string& path, const std::string& text) const {
        const auto file = m_dir / path;
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << text;
    }

    /// What is in a file of the created project.
    [[nodiscard]] auto read(const std::string& path) const -> std::string {
        std::ifstream in(m_dir / "work" / path, std::ios::binary);
        return in ? std::string { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() } : "(missing)";
    }

    /// A template called `test` with this `template.ini`.
    [[nodiscard]] auto makeTemplate(const std::string& ini) const -> ProjectTemplate {
        write("ide/templates/test/template.ini", ini);
        return ProjectTemplate::load(m_dir / "ide/templates/test").value();
    }

    /// Everything in `work`, with '/' at the end of a folder.
    [[nodiscard]] auto listWork() const -> std::set<std::string> {
        std::set<std::string> paths;
        if (fs::exists(m_dir / "work")) {
            for (const auto& entry : fs::recursive_directory_iterator(m_dir / "work")) {
                paths.insert(toUtf8(entry.path().lexically_relative(m_dir / "work")) + (entry.is_directory() ? "/" : ""));
            }
        }
        return paths;
    }

    [[nodiscard]] auto create(const NewProject& project) const { return project.create(*m_catalog, *m_config); }

    [[nodiscard]] auto load(const fs::path& file) const -> std::unique_ptr<Project> {
        auto loaded = Project::loadFrom(file, *m_catalog, *m_config);
        return loaded ? std::move(*loaded) : nullptr;
    }

    fs::path m_dir;
    std::unique_ptr<ConfigManager> m_config;
    std::unique_ptr<CompilerConfigCatalog> m_catalog;
};

// ---------------------------------------------------------------------------
// Templates
// ---------------------------------------------------------------------------

TEST_F(NewProjectTests, ReadsTemplate) {
    const auto source = makeTemplate(
        "[template]\n"
        "name=Static library\n"
        "order=3\n"
        "[build]\n"
        "type=staticLibrary\n"
        "main=src/___name___.bas\n"
        "methods=oneCall makefile unknown\n"
        "[targets/Release]\n"
        "output=bin/<$target>\n"
        "flags=-O 2\n"
        "[targets/Debug]\n"
        "publicIncludes=inc \"more inc\"\n"
        "[options/sdk]\n"
        "type=folder\n"
        "label=SDK folder\n"
        "required=yes\n"
        "[options/colour]\n"
        "type=choice\n"
        "choices=red \"dark blue\"\n"
        "value=dark blue\n"
    );
    EXPECT_EQ(source.id, "test");
    EXPECT_EQ(source.name, "Static library");
    EXPECT_EQ(source.order, 3);
    EXPECT_EQ(source.mainFile, "src/___name___.bas");
    EXPECT_EQ(source.methods, (std::vector { Method::OneCall, Method::Makefile }));
    EXPECT_EQ(source.settings.type, BuildSettings::OutputType::StaticLibrary);
    EXPECT_EQ(source.settings.method, Method::OneCall) << "the first that is allowed";

    ASSERT_EQ(source.settings.targets.size(), 2U);
    EXPECT_EQ(source.settings.targets[0].name, "Release") << "in the order of the file";
    EXPECT_EQ(source.settings.targets[0].settings.output, "bin/<$target>");
    EXPECT_EQ(source.settings.targets[0].settings.flags, "-O 2");
    EXPECT_EQ(source.settings.targets[1].name, "Debug");
    EXPECT_EQ(source.settings.targets[1].settings.publicIncludes, (Texts { "inc", "more inc" }));

    ASSERT_EQ(source.options.size(), 2U);
    EXPECT_EQ(source.options[0].key, "sdk") << "in the order of the file";
    EXPECT_EQ(source.options[0].type, OptionType::Folder);
    EXPECT_EQ(source.options[0].label, "SDK folder");
    EXPECT_TRUE(source.options[0].isRequired);
    EXPECT_EQ(source.options[1].type, OptionType::Choice);
    EXPECT_EQ(source.options[1].label, "colour") << "the key when it has no label";
    EXPECT_EQ(source.options[1].choices, (Texts { "red", "dark blue" }));
    EXPECT_EQ(source.options[1].value, "dark blue");
    EXPECT_FALSE(source.options[1].isRequired);
}

TEST_F(NewProjectTests, EmptyTemplateHasDefaults) {
    const auto source = makeTemplate("");
    EXPECT_EQ(source.name, "test");
    EXPECT_EQ(source.methods.size(), 4U);
    EXPECT_EQ(source.settings.type, BuildSettings::OutputType::Executable);
    EXPECT_EQ(source.settings.method, Method::Steps);
    ASSERT_EQ(source.settings.targets.size(), 2U);
    EXPECT_EQ(source.settings.targets[0].name, "Debug");
    EXPECT_EQ(source.settings.targets[1].name, "Release");
}

TEST_F(NewProjectTests, UserTemplatesReplaceTheOnesOfTheIde) {
    write("ide/templates/b-program/template.ini", "[template]\nname=Program\norder=1\n");
    write("ide/templates/a-library/template.ini", "[template]\nname=Library\norder=2\n");
    write("ide/templates/no-template/readme.txt", "");
    write("ide/templates/file.txt", "");
    write("user/templates/a-library/template.ini", "[template]\nname=My library\norder=2\n");
    write("user/templates/z-game/template.ini", "[template]\nname=Game\n");
    write("user/templates/a-tool/template.ini", "[template]\nname=Tool\n");

    const auto names = [&] {
        Texts result;
        for (const auto& source : ProjectTemplate::loadAll(*m_config)) {
            result.push_back(source.name);
        }
        return result;
    };
    EXPECT_EQ(names(), (Texts { "Program", "My library", "Tool", "Game" }));

    // Without READONLY, FBIde keeps everything in its own folder.
    fs::remove(m_dir / "ide/READONLY");
    makeConfig();
    EXPECT_EQ(names(), (Texts { "Program", "Library" }));
}

// ---------------------------------------------------------------------------
// Creating
// ---------------------------------------------------------------------------

TEST_F(NewProjectTests, CreatesProject) {
    const auto source = makeTemplate(
        "[build]\n"
        "type=staticLibrary\n"
        "main=src/___name___.bas\n"
        "[targets/Debug]\n"
        "output=bin/<$target>\n"
        "publicIncludes=inc\n"
        "publicDefines=___identifier____STATIC\n"
        "flags=-g -d \"NAME=___name___\"\n"
        "makeArguments=TARGET=<$target>\n"
    );
    write("ide/templates/test/files/src/___name___.bas", "#include \"___name___.bi\"\n'(c) ___year___, ____\nSub ___identifier___Run\nEnd Sub\n");
    write("ide/templates/test/files/src/other.bas", "");
    write("ide/templates/test/files/inc/___name___.bi", "Declare Sub ___identifier___Run\r\n");
    write("ide/templates/test/files.method.makefile/Makefile", "all:\n");

    const NewProject project { .source = source, .name = "my engine", .folder = m_dir / "work/my engine" };
    EXPECT_EQ(project.getProjectFile(), m_dir / "work/my engine/my engine.fbp");
    EXPECT_TRUE(project.findExisting().empty());
    const auto file = create(project);
    ASSERT_TRUE(file.has_value());
    EXPECT_EQ(*file, project.getProjectFile());

    EXPECT_EQ(listWork(), (std::set<std::string> {
                              "my engine/",
                              "my engine/my engine.fbp",
                              "my engine/src/",
                              "my engine/src/my engine.bas",
                              "my engine/src/other.bas",
                              "my engine/inc/",
                              "my engine/inc/my engine.bi",
                          }));
    const auto year = std::to_string(wxDateTime::Now().GetYear());
    EXPECT_EQ(read("my engine/src/my engine.bas"), "#include \"my engine.bi\"\n'(c) " + year + ", ____\nSub my_engineRun\nEnd Sub\n");
    EXPECT_EQ(read("my engine/inc/my engine.bi"), "Declare Sub my_engineRun\r\n");

    const auto loaded = load(*file);
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(loaded->getName(), "my engine");
    EXPECT_EQ(loaded->getSessionFile(), ".fbide/my engine/session.ini");
    const auto& root = loaded->getRoot()->path;
    EXPECT_NE(loaded->findByPath(root / "src/other.bas"), nullptr);
    EXPECT_NE(loaded->findByPath(root / "inc/my engine.bi"), nullptr);
    ASSERT_NE(loaded->getChosenMainFile(), nullptr);
    EXPECT_EQ(loaded->getChosenMainFile()->path, root / "src/my engine.bas");

    const auto& settings = loaded->getBuildSettings();
    EXPECT_EQ(settings.type, BuildSettings::OutputType::StaticLibrary);
    EXPECT_EQ(settings.method, Method::Steps);
    ASSERT_EQ(settings.targets.size(), 1U);
    const auto& target = settings.targets.front();
    EXPECT_EQ(target.name, "Debug");
    EXPECT_EQ(target.settings.output, "bin/<$target>") << "tags are for the build";
    EXPECT_EQ(target.settings.publicDefines, Texts { "my_engine_STATIC" });
    EXPECT_EQ(target.settings.flags, "-g -d \"NAME=my engine\"");
    EXPECT_TRUE(target.settings.makeArguments.empty()) << "only for make";
}

TEST_F(NewProjectTests, UsesFilesForTheMethod) {
    const auto source = makeTemplate("[targets/Debug]\nmakeArguments=\"FBC=<$fbc>\" \"TARGET=<$target>\"\n[targets/Other]\n");
    write("ide/templates/test/files/main.bas", "Print 1\n");
    write("ide/templates/test/files/readme.txt", "general\n");
    write("ide/templates/test/files.method.makefile/Makefile", "NAME = ___name___\n");
    write("ide/templates/test/files.method.makefile/readme.txt", "for make\n");

    const auto file = create({ .source = source, .name = "game", .folder = m_dir / "work", .method = Method::Makefile });
    ASSERT_TRUE(file.has_value());
    EXPECT_EQ(listWork(), (std::set<std::string> { "Makefile", "game.fbp", "main.bas", "readme.txt" }));
    EXPECT_EQ(read("Makefile"), "NAME = game\n");
    EXPECT_EQ(read("readme.txt"), "for make\n") << "replaces the one for all";

    const auto loaded = load(*file);
    ASSERT_NE(loaded, nullptr);
    const auto& settings = loaded->getBuildSettings();
    EXPECT_EQ(settings.method, Method::Makefile);
    ASSERT_EQ(settings.targets.size(), 2U);
    EXPECT_EQ(settings.targets[0].settings.makeArguments, (Texts { "FBC=<$fbc>", "TARGET=<$target>" }));
    EXPECT_EQ(settings.targets[1].settings.makeArguments, Texts { kCompilerForMake }) << "when the template has none";
}

TEST_F(NewProjectTests, PutsInTheOptions) {
    const auto source = makeTemplate(
        "[targets/Debug]\nincludes=___sdk___/inc\n"
        "[options/sdk]\ntype=folder\n"
        "[options/title]\ntype=text\n"
        "[options/colour]\ntype=choice\nchoices=red blue\n"
    );
    write("ide/templates/test/files/main.bas", "' ___title___ ___sdk___ ___colour___ ___unknown___\n");
    write("ide/templates/test/files.colour.red/red.bas", "");
    write("ide/templates/test/files.colour.blue/blue.bas", "");
    write("ide/templates/test/files.title.x/never.bas", "");

    const auto file = create({
        .source = source,
        .name = "game",
        .folder = m_dir / "work",
        .values = { { "sdk", "../my sdk" }, { "title", "___name___" }, { "colour", "blue" } },
    });
    ASSERT_TRUE(file.has_value());
    EXPECT_EQ(read("main.bas"), "' ___name___ ../my sdk blue ___unknown___\n") << "what is put in is not looked at again";
    EXPECT_EQ(listWork(), (std::set<std::string> { "blue.bas", "game.fbp", "main.bas" }));
    const auto loaded = load(*file);
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(loaded->getBuildSettings().targets.front().settings.includes, Texts { "../my sdk/inc" });
}

TEST_F(NewProjectTests, CopiesBinaryFilesAsTheyAre) {
    const auto source = makeTemplate("");
    const std::string content("\0___name___\r\n\xFF", 14);
    write("ide/templates/test/files/___name___.bin", content);
    ASSERT_TRUE(create({ .source = source, .name = "game", .folder = m_dir / "work" }).has_value());
    EXPECT_EQ(read("game.bin"), content);
}

TEST_F(NewProjectTests, WorksWithNamesInOtherLanguages) {
    const auto source = makeTemplate("[build]\nmain=___name___.bas\n");
    write("ide/templates/test/files/___name___.bas", "' ___name___ ___identifier___\n");
    const auto name = wxString::FromUTF8("m\xC3\xA4ng \xE3\x82\xB2");
    const auto file = create({ .source = source, .name = name, .folder = m_dir / "work" / toFsPath(name) });
    ASSERT_TRUE(file.has_value());
    const auto loaded = load(*file);
    ASSERT_NE(loaded, nullptr);
    ASSERT_NE(loaded->getChosenMainFile(), nullptr);
    EXPECT_EQ(loaded->getChosenMainFile()->name(), name + ".bas");
    std::ifstream in(loaded->getChosenMainFile()->path, std::ios::binary);
    EXPECT_EQ((std::string { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() }), "' m\xC3\xA4ng \xE3\x82\xB2 m_ng__\n");
}

TEST_F(NewProjectTests, NeverReplacesFiles) {
    const auto source = makeTemplate("");
    write("ide/templates/test/files/src/main.bas", "new\n");
    write("ide/templates/test/files/src/other.bas", "new\n");
    write("work/src/main.bas", "old\n");
    write("work/game.fbp", "old\n");

    const NewProject project { .source = source, .name = "game", .folder = m_dir / "work" };
    const std::vector<fs::path> existing { m_dir / "work/src/main.bas", m_dir / "work/game.fbp" };
    EXPECT_EQ(project.findExisting(), existing);
    const auto file = create(project);
    ASSERT_FALSE(file.has_value());
    EXPECT_EQ(file.error().kind, Kind::Exists);
    EXPECT_EQ(file.error().files, existing);
    EXPECT_EQ(listWork(), (std::set<std::string> { "game.fbp", "src/", "src/main.bas" }));
    EXPECT_EQ(read("src/main.bas"), "old\n");

    // Other files don't matter.
    fs::remove(m_dir / "work/src/main.bas");
    fs::remove(m_dir / "work/game.fbp");
    write("work/src/mine.bas", "old\n");
    EXPECT_TRUE(create(project).has_value());
    EXPECT_EQ(read("src/mine.bas"), "old\n");
}

TEST_F(NewProjectTests, RemovesWhatItWroteWhenItFails) {
    const auto source = makeTemplate("");
    write("ide/templates/test/files/a/first.bas", "");
    write("ide/templates/test/files/b/second.bas", "");
    write("work/game/b", "a file where a folder must go\n");
    const auto file = create({ .source = source, .name = "game", .folder = m_dir / "work/game" });
    ASSERT_FALSE(file.has_value());
    EXPECT_EQ(file.error().kind, Kind::Failed);
    EXPECT_EQ(file.error().files, std::vector { m_dir / "work/game/b" });
    EXPECT_EQ(listWork(), (std::set<std::string> { "game/", "game/b" }));
}

TEST_F(NewProjectTests, StaysInItsFolder) {
    const auto source = makeTemplate("[options/where]\n");
    write("ide/templates/test/files/___where___.bas", "");
    const auto file = create({ .source = source, .name = "game", .folder = m_dir / "work/game", .values = { { "where", "../out" } } });
    ASSERT_FALSE(file.has_value());
    EXPECT_EQ(file.error().kind, Kind::Failed);
    EXPECT_TRUE(listWork().empty());
}

TEST_F(NewProjectTests, MakesIdentifiers) {
    EXPECT_EQ(makeIdentifier("engine"), "engine");
    EXPECT_EQ(makeIdentifier("My Engine-2"), "My_Engine_2");
    EXPECT_EQ(makeIdentifier("3d"), "_3d");
    EXPECT_EQ(makeIdentifier(wxString::FromUTF8("\xE3\x82\xB2")), "project") << "_ alone means something else";
}

// ---------------------------------------------------------------------------
// The templates that come with FBIde
// ---------------------------------------------------------------------------

namespace {
auto loadBundled() -> std::vector<ProjectTemplate> {
    std::vector<ProjectTemplate> templates;
    for (const auto* id : { "console-app", "gui-app", "static-library", "dynamic-library", "empty-project" }) {
        auto loaded = ProjectTemplate::load(fs::path(FBIDE_TEST_DATA_DIR "../../resources/ide/templates") / id);
        EXPECT_TRUE(loaded.has_value()) << id;
        if (loaded) {
            templates.push_back(std::move(*loaded));
        }
    }
    return templates;
}
} // namespace

TEST_F(NewProjectTests, BundledTemplatesAreComplete) {
    int order = 0;
    for (const auto& source : loadBundled()) {
        SCOPED_TRACE(source.id);
        EXPECT_GT(source.order, order);
        order = source.order;
        EXPECT_NE(source.name, source.id);
        EXPECT_TRUE(fs::is_regular_file(source.getIconFile()));

        for (const auto method : source.methods) {
            const auto folder = m_dir / "work" / toFsPath(source.id) / std::to_string(std::to_underlying(method));
            const auto file = create({ .source = source, .name = "my engine", .folder = folder, .method = method });
            ASSERT_TRUE(file.has_value());
            const auto loaded = load(*file);
            ASSERT_NE(loaded, nullptr);
            EXPECT_EQ(loaded->getChosenMainFile() == nullptr, source.id == "empty-project");
            EXPECT_EQ(loaded->getBuildSettings().method, method);
            for (const auto& entry : fs::recursive_directory_iterator(folder)) {
                EXPECT_EQ(toUtf8(entry.path()).find("___"), std::string::npos) << entry.path();
                if (entry.is_regular_file()) {
                    EXPECT_EQ(read(toUtf8(entry.path().lexically_relative(m_dir / "work"))).find("___"), std::string::npos) << entry.path();
                }
            }
        }
    }
}

TEST_F(NewProjectTests, BundledTemplatesBuild) {
    wxString fbc;
    if (!wxGetEnv("FBIDE_TEST_FBC", &fbc)) {
        GTEST_SKIP() << "FBIDE_TEST_FBC is not set";
    }
    m_config->config()["compiler"]["path"] = fbc;
    m_catalog->reload();
#ifdef __WXMSW__
    const FbcSystem system { .name = "win64", .family = FbcSystem::Family::Windows };
#elifdef __WXMAC__
    const FbcSystem system { .name = "darwin", .family = FbcSystem::Family::MacOS };
#else
    const FbcSystem system { .name = "linux", .family = FbcSystem::Family::Linux };
#endif
    const auto make = findMake(*m_config);

    const auto run = [](const wxString& command, const fs::path& folder, const wxEnvVariableHashMap& variables) {
        wxExecuteEnv env { .cwd = toWxString(folder), .env = variables };
        wxArrayString output;
        wxArrayString errors;
        const auto code = wxExecute(command, output, errors, wxEXEC_SYNC | wxEXEC_NOEVENTS, &env);
        return code == 0 && errors.empty() ? wxString {} : command + "\n" + wxJoin(output, '\n') + wxJoin(errors, '\n');
    };
    for (const auto& source : loadBundled()) {
        if (source.id == "empty-project") {
            continue;
        }
        for (const auto method : { Method::OneCall, Method::MainFile, Method::Makefile }) {
            if (method == Method::Makefile && make.empty()) {
                continue;
            }
            SCOPED_TRACE(source.id + " " + std::to_string(std::to_underlying(method)));
            const auto folder = m_dir / "work" / toFsPath(source.id) / std::to_string(std::to_underlying(method));
            const auto file = create({ .source = source, .name = "my engine", .folder = folder, .method = method });
            ASSERT_TRUE(file.has_value());
            const auto project = load(*file);
            ASSERT_NE(project, nullptr);

            // As a copy of a target is called, unless the user changes it.
            auto settings = project->getBuildSettings();
            settings.targets.front().name = "Debug (copy)";
            project->setBuildSettings(settings);
            const auto output = project->getOutputPath(system);
            EXPECT_EQ(toUtf8(output.parent_path().lexically_relative(project->getRoot()->path)), "bin/Debug (copy)");
            if (method == Method::Makefile) {
                using Purpose = MakeCommand::Purpose;
                const auto runMake = [&](const Purpose purpose) {
                    const auto call = makeShellCall(MakeCommand::forProject(*project, system, *m_config, make, purpose).toShell(), {});
                    return run(call.commandLine, folder, call.environment);
                };
                EXPECT_EQ(runMake(Purpose::Build), "");
                EXPECT_TRUE(fs::is_regular_file(output)) << output;
                const auto time = fs::last_write_time(output);
                EXPECT_EQ(runMake(Purpose::Build), "");
                EXPECT_EQ(fs::last_write_time(output), time) << "nothing has changed";
                EXPECT_EQ(runMake(Purpose::Clean), "");
                EXPECT_FALSE(fs::exists(output.parent_path()));
            } else {
                fs::create_directories(output.parent_path());
                const auto modules = project->getModules();
                const auto job = CompileJob::forProject(*project, modules, project->getMainFile(modules), system);
                EXPECT_EQ(run(job.command.build(project->getCompilerConfig(nullptr), *m_config), folder, makeEnvironment({})), "");
                EXPECT_TRUE(fs::is_regular_file(output)) << output;
            }
        }
    }
}

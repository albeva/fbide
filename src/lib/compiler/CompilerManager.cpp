//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "CompilerManager.hpp"
#include <thread>
#include <wx/choicdlg.h>
#include <wx/dir.h>
#include <wx/richmsgdlg.h>
#include "AsyncProcess.hpp"
#include "BuildCommands.hpp"
#include "BuildPlan.hpp"
#include "BuildRunner.hpp"
#include "BuildTask.hpp"
#include "CommandRunner.hpp"
#include "CompileCommand.hpp"
#include "CompilerConfigCatalog.hpp"
#include "FbcAutoDetect.hpp"
#include "FbcDefines.hpp"
#include "FbcOutput.hpp"
#include "MakeCommand.hpp"
#include "SourceQuery.hpp"
#include "app/Context.hpp"
#include "config/ConfigManager.hpp"
#include "document/Document.hpp"
#include "document/DocumentIO.hpp"
#include "document/DocumentManager.hpp"
#include "document/DocumentPath.hpp"
#include "editor/Editor.hpp"
#include "settings/SettingsDialog.hpp"
#include "ui/CompilerLog.hpp"
#include "ui/UIManager.hpp"
#include "utils/BackgroundWorker.hpp"
#include "utils/PathConversions.hpp"
#include "workspace/BuildFlags.hpp"
#include "workspace/EphemeralProject.hpp"
#include "workspace/ProjectDependencies.hpp"
#include "workspace/WorkspaceManager.hpp"
using namespace fbide;

struct CompilerManager::ProjectBuild final {
    /// One of the projects that are built.
    struct Part final {
        const Project* project;
        BuildCommands commands;
    };

    ProjectBase::Id project;     ///< The open one.
    Project::BuildInputs inputs; ///< To notice when they change during the build.
    bool run;                    ///< After the build.
    std::shared_ptr<const ProjectDependencies> dependencies;
    std::vector<std::unique_ptr<wxSingleInstanceChecker>> locks; ///< Of all parts, as they use what the others make.
    std::vector<Part> parts;                                     ///< In the order in which they are built. The last one is the open project. None for Clean.
    std::unordered_set<wxString> written;                        ///< For `describeBuild`.
    BuildReport report;
    std::size_t current = 0;                   ///< Index in `parts`.
    bool stopped = false;                      ///< The user ended it, or closed the project.
    std::unique_ptr<CommandRunner> command {}; ///< The one before the build of a part, or make, while it runs.
};

CompilerManager::CompilerManager(Context& ctx)
: m_ctx(ctx)
, m_catalog(std::make_unique<CompilerConfigCatalog>(ctx.getConfigManager()))
, m_worker(std::make_unique<BackgroundWorker>()) {
    m_catalog->reload();
}

CompilerManager::~CompilerManager() {
    // Sever any in-flight async work so a late process completion can't
    // touch this freed manager.
    for (const auto& query : m_systemQueries | std::views::values) {
        if (query.process != nullptr) {
            query.process->detach();
        }
    }
#ifdef __WXMSW__
    if (m_detect) {
        m_detect->detach();
    }
#endif
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

void CompilerManager::compile() {
    build(ProjectBase::Capability::Compile);
}

void CompilerManager::compileAndRun() {
    build(ProjectBase::Capability::CompileAndRun);
}

void CompilerManager::rebuild() {
    build(ProjectBase::Capability::Rebuild);
}

void CompilerManager::build(const ProjectBase::Capability action, const bool isAsked) {
    auto* project = getActiveProject(action);
    if (project == nullptr) {
        return;
    }
    if (!project->isEphemeral()) {
        buildProject(static_cast<Project&>(*project), action, isAsked);
        return;
    }
    auto* doc = m_ctx.getDocumentManager().getActive();
    if (!ensureSaved(*doc) || getActiveProject(action) != project) {
        // Saved under another name it may be no source any more.
        return;
    }
    const bool run = action == ProjectBase::Capability::CompileAndRun;
    const auto& cfg = project->getCompilerConfig(doc);
    if (!ensureCompilable(cfg) || (run && !ensureRunnable(cfg))) {
        return;
    }

    m_task = std::make_unique<BuildTask>(m_ctx, *project, doc);
    const auto job = CompileJob::forFile(toWxString(doc->getFilePath()));
    if (run) {
        m_task->compileAndRun(job, false);
    } else {
        m_task->compile(job);
    }
}

void CompilerManager::buildProject(Project& project, const ProjectBase::Capability action, const bool isAsked) {
    if (!waitForSystem(project, [this, action] { build(action); })) {
        return;
    }
    project.refreshDependencies();
    const auto dependencies = project.getDependencies();
    if (!dependencies->problems.empty()) {
        showBuildProblem(describeProblem(dependencies->problems.front(), m_ctx.getConfigManager().locale()));
        return;
    }
    if (!dependencies->projects.empty()) {
        m_ctx.getDocumentManager().refreshIntellisenseConfig(); // they may have others than before
    }
    std::vector<const Project*> projects;
    std::ranges::transform(dependencies->projects, std::back_inserter(projects), [](const auto& other) { return other.get(); });
    projects.push_back(&project);

    // Everything that can keep one of them from being built comes before the first one is.
    const auto& cfg = project.getCompilerConfig(nullptr);
    const auto system = getSystem(cfg);
    // The source may say what is built, and is read from the disk.
    if (!isAsked && std::ranges::any_of(projects, hasSourceOptions)) {
        if (ensureSaved(project) && ensureCompilable(cfg) && ensureMainFiles(project, projects)) {
            waitForSourceOptions(project, projects, [this, action] { build(action, true); });
        }
        return;
    }
    const auto files = findWrittenFiles(projects, system);
    if (const auto clash = findClash(files)) {
        auto message = m_ctx.tr("project.build.dependencies.sameFile");
        message.Replace("{file}", toWxString(clash->first.path));
        showBuildProblem(message + "\n\n" + toWxString(clash->first.project->getProjectFile()) + "\n" + toWxString(clash->second.project->getProjectFile()));
        return;
    }
    if (!std::ranges::all_of(projects, [&](const Project* part) { return checkFlags(*part); }) || !ensureSaved(project)) {
        return;
    }
    const bool run = action == ProjectBase::Capability::CompileAndRun;
    if (!ensureCompilable(cfg) || (run && !ensureRunnable(cfg)) || !ensureMainFiles(project, projects)) {
        return;
    }
    const auto make = ensureMake(projects);
    if (!make) {
        return;
    }
    auto locks = lockBuild(projects);
    if (locks.empty()) {
        return;
    }
    std::vector<ProjectBuild::Part> parts;
    for (const auto* part : projects) {
        auto commands = BuildCommands::forProject(*part, system, m_ctx.getConfigManager(), *make);
        if (!checkCommands(*part, commands)) {
            return;
        }
        parts.push_back({ .project = part, .commands = std::move(commands) });
    }

    std::unordered_set<wxString> written;
    for (const auto& file : files) {
        written.insert(spellingKey(file.path));
    }
    project.setArtefact(nullptr, {}); // as in `BuildTask::prepare`
    m_build = std::make_unique<ProjectBuild>(ProjectBuild {
        .project = project.getId(),
        .inputs = project.getBuildInputs(),
        .run = run,
        .dependencies = dependencies,
        .locks = std::move(locks),
        .parts = std::move(parts),
        .written = std::move(written),
        .report = BuildReport(m_ctx, project, nullptr),
    });
    m_build->report.start();
    if (action == ProjectBase::Capability::Rebuild) {
        startClean(project, system, *make);
    } else {
        buildNext();
    }
}

auto CompilerManager::canGoOn() -> bool {
    auto& build = *m_build;
    const auto* project = findBuilt();
    if (build.stopped || project == nullptr) {
        endBuild(build.report.summary(m_ctx.tr("project.build.stopped"), true), CompilerLog::Style::Warning);
        return false;
    }
    if (project->getBuildInputs() != build.inputs) {
        const auto status = build.report.summary(m_ctx.tr("project.build.stopped"));
        const auto message = m_ctx.tr("project.build.settingsChanged");
        build.report.addMessages({ { .severity = FbcSeverity::Error, .text = message } });
        m_ctx.getUIManager().getCompilerLog().add(message);
        endBuild(status, CompilerLog::Style::Warning);
        return false;
    }
    return true;
}

auto CompilerManager::findBuilt() const -> Project* {
    const auto projects = m_ctx.getWorkspaceManager().getProjects();
    const auto it = std::ranges::find(projects, m_build->project, [](const Project* project) { return project->getId(); });
    return it != projects.end() ? *it : nullptr;
}

void CompilerManager::buildNext() {
    if (!canGoOn()) {
        return;
    }
    auto& build = *m_build;
    const auto& part = build.parts[build.current];
    if (build.parts.size() > 1) {
        build.report.setProject(*part.project, build.current, build.parts.size());
    }
    if (part.commands.before.empty()) {
        continueBuild();
        return;
    }
    runCommand(CommandRunner::When::Before, [this] { continueBuild(); });
}

void CompilerManager::endBuild(const wxString& status, const CompilerLog::Style style) {
    if (!status.empty()) {
        m_ctx.getUIManager().getCompilerLog().add(status, style);
    }
    m_build.reset();
    m_ctx.getUIManager().setCompilerState(UIState::None);
    m_ctx.getUIManager().getMainFrame()->SetStatusText(status);
}

void CompilerManager::onProjectBuilt(const bool success) {
    if (!success || ++m_build->current == m_build->parts.size()) {
        m_build.reset();
        return;
    }
    // Later, as the one that calls this is replaced then.
    m_ctx.getUIManager().CallAfter([this] {
        if (m_build != nullptr) { // else FBIde closes
            buildNext();
        }
    });
}

auto CompilerManager::checkCommands([[maybe_unused]] const Project& project, [[maybe_unused]] const BuildCommands& commands) const -> bool {
#ifdef __WXMSW__
    if (commands.empty()) {
        return true;
    }
    // cmd can't have such a folder as the current one, and would run in that of Windows.
    if (const auto folder = toWxString(commands.directory); folder.StartsWith("\\\\")) {
        showBuildProblem(project, wxString::Format(m_ctx.tr("project.build.commands.networkFolder"), folder));
        return false;
    }
    const auto isTooLong = [](const wxString& text) { return text.length() > kMaxCommandLength; };
    if (isTooLong(commands.before) || isTooLong(commands.after) || std::ranges::any_of(commands.variables | std::views::values, isTooLong)) {
        showBuildProblem(project, wxString::Format(m_ctx.tr("project.build.commands.tooLong"), kMaxCommandLength));
        return false;
    }
#endif
    return true;
}

void CompilerManager::continueBuild() {
    auto& build = *m_build;
    auto& part = build.parts[build.current];
    const auto& project = *part.project;
    const auto& cfg = project.getCompilerConfig(nullptr);
    const auto system = getSystem(cfg);
    if (project.getBuildSettings().method == BuildSettings::Method::Makefile) {
        if (project.getUsedLibraries(system).dynamic.empty()) { // where to put the output is up to the makefile
            buildWithMake();
        } else {
            prepareOutput(project, system, [this] { buildWithMake(); });
        }
        return;
    }
    const auto sources = findSources(project, build.parts.size() == 1); // with others, one call would never be up to date
    if (!sources) {
        endBuild({});
        return;
    }
    // The project may change while the output folder is prepared, so describe the build before.
    if (sources->isOneCall) {
        std::vector<wxString> options;
        if (project.getBuildSettings().isSingleCall() && !project.getBuildSettings().useCmdline && hasCmdline(cfg)) {
            options = { "-z", "nocmdline" };
        }
        auto job = CompileJob::forProject(project, sources->modules, sources->main, system, options);
        if (!isReadable(project, job.command.findUnreadable())) {
            endBuild({});
            return;
        }
        job.commands = std::move(part.commands);
        prepareOutput(project, system, [this, job = std::move(job)] { buildInOneCall(job); });
        return;
    }
    auto request = describeBuild(project, sources->modules, sources->main, system, m_ctx.getConfigManager(), build.written);
    if (!isReadable(project, request.unreadable)) {
        endBuild({});
        return;
    }
    prepareOutput(project, system, [this, request = std::move(request)] { buildInSteps(request); });
}

void CompilerManager::prepareOutput(const Project& project, const FbcSystem& system, std::function<void()> then) {
    m_ctx.getUIManager().setCompilerState(UIState::Compiling);
    m_build->report.showProgress(m_ctx.tr("status.compiling"));
    const auto folder = project.getOutputPath(system).parent_path();
    m_worker->run(
        // Before the command after the build, which may run the program.
        [folder, libraries = project.getUsedLibraries(system).dynamic] { return prepareOutputFolder(folder, libraries); },
        [this, folder, then = std::move(then)](const std::filesystem::path& failed) {
            if (!canGoOn()) {
                return;
            }
            if (failed.empty()) {
                then();
                return;
            }
            const auto message = failed == folder
                                   ? wxString::Format(m_ctx.tr("project.build.outputFolder"), toWxString(folder))
                                   : wxString::Format(m_ctx.tr("project.build.notCopied"), toWxString(failed), toWxString(folder));
            showBuildProblem(*m_build->parts[m_build->current].project, message);
            endBuild({});
        }
    );
}

void CompilerManager::buildInOneCall(CompileJob job) {
    auto& build = *m_build;
    const bool isLast = build.current + 1 == build.parts.size();
    job.started = startOneCall(job.buildFolder);
    m_task = std::make_unique<BuildTask>(m_ctx, *findBuilt(), nullptr);
    m_task->take(build.report, isLast, [this](const bool success) { onProjectBuilt(success); });
    if (build.run && isLast) {
        m_task->compileAndRun(job, false);
    } else {
        m_task->compile(job);
    }
}

void CompilerManager::buildWithMake() {
    auto& build = *m_build;
    const auto& part = build.parts[build.current];
    const bool isLast = build.current + 1 == build.parts.size();
    if (isLast) {
        const auto system = getSystem(part.project->getCompilerConfig(nullptr));
        m_task = std::make_unique<BuildTask>(m_ctx, *findBuilt(), nullptr);
        m_task->prepare(toWxString(part.project->getOutputPath(system)), toWxString(part.project->getRunDirectory(system)), build.run);
    }
    runCommand(CommandRunner::When::Build, [this] {
        if (m_build->parts[m_build->current].commands.after.empty()) {
            onMade();
        } else {
            runCommand(CommandRunner::When::After, [this] { onMade(); });
        }
    });
}

void CompilerManager::onMade() {
    auto& build = *m_build;
    const auto& project = *build.parts[build.current].project;
    const auto& cfg = project.getCompilerConfig(nullptr);
    const auto output = project.getOutputPath(getSystem(cfg));
    const bool isLast = build.current + 1 == build.parts.size();
    std::error_code ec;
    const bool isThere = std::filesystem::exists(output, ec);
    auto problem = m_ctx.tr("project.build.make.noOutput");
    problem.Replace("{file}", toWxString(output));
    if (!isLast) {
        if (!isThere && project.getOutputType() != BuildSettings::OutputType::Executable) { // the next project needs it
            build.report.addMessages({ { .severity = FbcSeverity::Error, .text = problem } });
            endBuild(build.report.summary(m_ctx.tr("project.build.failed")), CompilerLog::Style::Error);
            return;
        }
        onProjectBuilt(true);
        return;
    }
    const auto status = build.report.summary(m_ctx.tr("project.build.done"));
    build.report.logEnd(status, CompilerLog::Style::Success, cfg, isThere ? output : std::filesystem::path {});
    m_ctx.getUIManager().setCompilerState(UIState::None);
    m_ctx.getUIManager().getMainFrame()->SetStatusText(status);
    const bool isRun = build.run;
    onProjectBuilt(true); // `build` and `project` may be gone after this
    auto* built = m_task->getProject();
    if (built != nullptr && static_cast<const Project*>(built)->hasRunRule()) {
        if (isRun) {
            runWithMake(static_cast<Project&>(*built));
        }
    } else if (isThere) {
        m_task->finishBuild();
    } else if (isRun) {
        showBuildProblem(problem);
    }
}

void CompilerManager::runWithMake(Project& project) {
    const auto make = ensureMake({ &project });
    if (!make) {
        return;
    }
    const auto& config = m_ctx.getConfigManager();
    const auto system = getSystem(project.getCompilerConfig(nullptr));
    const auto command = MakeCommand::forProject(project, system, config, *make, MakeCommand::Purpose::Run);
    m_task = std::make_unique<BuildTask>(m_ctx, project, nullptr);
    m_task->setRunArguments(command.toParameters(), BuildCommands::forProject(project, system, config, *make).variables);
    m_task->run(toWxString(command.program), toWxString(project.getRoot()->path), false);
}

void CompilerManager::runCommand(const CommandRunner::When when, std::function<void()> then) {
    auto& build = *m_build;
    build.command = std::make_unique<CommandRunner>(m_ctx, build.report, when, [this, then = std::move(then)](const wxString& failure) {
        m_build->command.reset();
        if (!failure.empty()) {
            endBuild(failure, m_build->stopped ? CompilerLog::Style::Warning : CompilerLog::Style::Error);
        } else if (canGoOn()) {
            then();
        }
    });
    build.command->start(build.parts[build.current].commands);
}

void CompilerManager::buildInSteps(BuildRequest request) {
    auto& build = *m_build;
    auto& [projectPointer, commands] = build.parts[build.current];
    const auto& project = *projectPointer;
    const bool isLast = build.current + 1 == build.parts.size();
    const auto& cfg = project.getCompilerConfig(nullptr);
    if (isLast) {
        const auto system = getSystem(cfg);
        m_task = std::make_unique<BuildTask>(m_ctx, *findBuilt(), nullptr);
        m_task->prepare(toWxString(project.getOutputPath(system)), toWxString(project.getRunDirectory(system)), build.run);
    }
    const auto recordFile = request.buildFolder / BuildRecord::kFileName;
    m_runner = std::make_unique<BuildRunner>(
        m_ctx, *m_worker,
        BuildRunner::Job {
            .request = std::move(request),
            .recordFile = recordFile,
            .config = cfg,
            .commands = std::move(commands),
            .report = build.report,
            .isLast = isLast,
            .processes = getProcessCount(),
        },
        [this, isLast](const bool success) {
            onProjectBuilt(success);
            if (success && isLast) {
                m_task->finishBuild();
            }
        }
    );
    m_runner->start();
}

void CompilerManager::clean(const bool isAsked) {
    auto* active = getActiveProject(ProjectBase::Capability::Rebuild);
    if (active == nullptr) {
        return;
    }
    auto& project = static_cast<Project&>(*active);
    if (!waitForSystem(project, [this] { clean(); })) { // the name of the output depends on it
        return;
    }
    if (!isAsked && hasSourceOptions(&project)) { // and so it does on these
        waitForSourceOptions(project, { &project }, [this] { clean(true); });
        return;
    }
    const auto make = ensureMake({ &project });
    if (!make) {
        return;
    }
    auto locks = lockBuild({ &project });
    if (locks.empty()) {
        return;
    }
    m_build = std::make_unique<ProjectBuild>(ProjectBuild {
        .project = project.getId(),
        .inputs = {},
        .run = false,
        .dependencies = {},
        .locks = std::move(locks),
        .parts = {},
        .written = {},
        .report = BuildReport(m_ctx, project, nullptr),
    });
    startClean(project, getSystem(project.getCompilerConfig(nullptr)), *make);
}

void CompilerManager::cleanWithMake(const Project& project, const BuildCommands& commands) {
    if (!checkCommands(project, commands)) {
        endBuild({});
        return;
    }
    auto& build = *m_build;
    build.report.start({}, "commands.clean.name"); // unless it is a rebuild, which has started
    build.command = std::make_unique<CommandRunner>(m_ctx, build.report, CommandRunner::When::Clean, [this](const wxString& failure) {
        m_build->command.reset();
        if (!failure.empty()) {
            endBuild(failure, m_build->stopped ? CompilerLog::Style::Warning : CompilerLog::Style::Error);
        } else if (!m_build->parts.empty()) {
            buildNext();
        } else {
            endBuild(m_ctx.tr("project.build.cleaned"), CompilerLog::Style::Success);
        }
    });
    build.command->start(commands);
}

void CompilerManager::startClean(Project& project, const FbcSystem& system, const std::filesystem::path& make) {
    project.setArtefact(nullptr, {});
    if (project.getBuildSettings().method == BuildSettings::Method::Makefile) {
        cleanWithMake(project, BuildCommands::forProject(project, system, m_ctx.getConfigManager(), make));
        return;
    }
    auto& ui = m_ctx.getUIManager();
    ui.setCompilerState(UIState::Compiling);
    ui.getMainFrame()->SetStatusText(m_ctx.tr("project.build.cleaning"));
    const auto files = BuiltFiles::of(project, system);
    m_worker->run(
        [files] { return cleanBuild(files); },
        [this, root = files.root](const CleanResult& result) {
            const auto name = [&](const std::filesystem::path& path) { return wxString::FromUTF8(shortName(path, root)); };
            if (!result.failed.empty()) {
                showBuildProblem(wxString::Format(m_ctx.tr("project.build.notDeleted"), name(result.failed)));
                endBuild({});
            } else if (!m_build->parts.empty()) {
                buildNext();
            } else {
                endBuild({});
                m_ctx.getUIManager().getMainFrame()->SetStatusText(
                    result.kept.empty() ? m_ctx.tr("project.build.cleaned") : wxString::Format(m_ctx.tr("project.build.cleanedExcept"), name(result.kept))
                );
            }
        }
    );
}

void CompilerManager::compileFile() {
    if (getActiveProject(ProjectBase::Capability::CompileFile) == nullptr || getActiveSource() == nullptr) {
        return;
    }
    const auto& workspace = m_ctx.getWorkspaceManager();
    auto& project = workspace.getBuildRoot(workspace.getProjectOf(*getActiveSource()));
    if (!waitForSystem(project, [this] { compileFile(); })) {
        return;
    }
    project.refreshDependencies(); // the file may include some of theirs, or be one of theirs
    // Its own project has the settings for it.
    const auto ownerOf = [&](const Project::Node& file) { return &static_cast<const Project&>(workspace.getBuildProject(workspace.getProjectOf(file))); };
    if (!checkFlags(*ownerOf(*getActiveSource())) || !ensureSaved(project)) {
        return;
    }
    const auto* source = getActiveSource(); // may have been saved under another name
    const auto& cfg = project.getCompilerConfig(nullptr);
    if (source == nullptr || !ensureCompilable(cfg)) {
        return;
    }
    const auto dependencies = project.getDependencies(); // has the owner
    const auto* owner = ownerOf(*source);
    if (const auto* copy = owner->findByPath(source->path)) {
        source = copy;
    } else { // could not be saved in the project file
        owner = &workspace.getProjectOf(*source);
    }
    const auto job = makeCheck(*owner, *source, owner->getMainFile(owner->getModules()), getSystem(cfg));
    if (isReadable(*owner, job.command.findUnreadable())) {
        m_task = std::make_unique<BuildTask>(m_ctx, project, nullptr);
        m_task->compile(job);
    }
}

auto CompilerManager::getActiveSource() const -> const Project::Node* {
    const auto* doc = m_ctx.getDocumentManager().getActive();
    const auto* node = doc != nullptr ? doc->getNode() : nullptr;
    return node != nullptr && Project::isSource(*node) ? node : nullptr;
}

void CompilerManager::run() {
    auto* project = getActiveProject(ProjectBase::Capability::Run);
    if (project == nullptr) {
        return;
    }
    auto* doc = project->isEphemeral() ? m_ctx.getDocumentManager().getActive() : nullptr;
    if (auto* opened = doc == nullptr ? static_cast<Project*>(project) : nullptr;
        opened != nullptr && opened->getBuildSettings().method == BuildSettings::Method::Makefile && opened->hasRunRule()) {
        if (ensureRunnable(opened->getCompilerConfig(nullptr))) {
            m_ctx.getUIManager().getCompilerLog().clear();
            runWithMake(*opened); // a rule that needs the program builds it
        }
        return;
    }

    const auto artefact = project->getArtefact(doc);
    std::error_code ec;
    if (artefact.empty() || !std::filesystem::exists(artefact, ec)) {
        const auto res = wxMessageBox(
            m_ctx.tr("messages.compileFirst"), m_ctx.tr("messages.compileQuestion"),
            wxYES_NO | wxICON_QUESTION
        );
        if (res == wxNO) {
            return;
        }
        compileAndRun();
        return;
    }

    const auto& cfg = project->getCompilerConfig(doc);
    if (!ensureRunnable(cfg)) {
        return;
    }

    const auto directory = doc != nullptr ? artefact.parent_path() : static_cast<const Project*>(project)->getRunDirectory(getSystem(cfg));
    m_ctx.getUIManager().getCompilerLog().clear();
    m_task = std::make_unique<BuildTask>(m_ctx, *project, doc);
    m_task->run(toWxString(artefact), toWxString(directory), false);
}

void CompilerManager::quickRun() {
    auto* project = getActiveProject(ProjectBase::Capability::QuickRun);
    if (project == nullptr) {
        return;
    }
    // Only a standalone file can be run like this, so there is an active one.
    auto* doc = m_ctx.getDocumentManager().getActive();

    const auto& cfg = project->getCompilerConfig(doc);
    if (!ensureCompilable(cfg) || !ensureRunnable(cfg)) {
        return;
    }

    // Determine temp folder from current file or IDE path
    const auto filePath = doc->getFilePath();
    std::filesystem::path tempFolder;
    if (filePath.empty()) {
        std::error_code ec;
        tempFolder = std::filesystem::current_path(ec);
    } else {
        tempFolder = filePath.parent_path();
    }

    // Save content to temp file — preserve doc encoding so the compiler
    // sees bytes matching what the user sees.
    const auto tempFile = tempFolder / BuildTask::TEMPNAME;
    if (DocumentIO::save(tempFile, doc->getEditor()->GetText(), doc->getEncoding(), doc->getEolMode()) != DocumentIO::SaveResult::Success) {
        return;
    }

    m_task = std::make_unique<BuildTask>(m_ctx, *project, doc);
    m_task->compileAndRun(CompileJob::forFile(toWxString(tempFile)), true);
}

void CompilerManager::killProcess() {
    if (endWaiting()) {
        m_sourceQuery.reset();
        return;
    }
    if (m_build != nullptr) {
        m_build->stopped = true; // also when nothing runs just now
    }
    if (m_build != nullptr && m_build->command != nullptr) {
        m_build->command->stop();
    } else if (m_runner != nullptr && m_runner->isRunning()) {
        m_runner->stop();
    } else if (m_task != nullptr && m_task->isRunning()) {
        m_task->kill();
    }
}

void CompilerManager::stopBuild(const Project& project) {
    if (m_waitingToBuild == project.getId()) {
        endWaiting();
        m_sourceQuery.reset(); // only then, as a build of another project may wait for it
    }
    const bool isCompiled = m_task != nullptr && m_task->isCompiling() && m_task->getProject() == &project; // one file
    if (isCompiled || (m_build != nullptr && m_build->project == project.getId())) {
        killProcess();
    }
}

void CompilerManager::shutDown() {
    m_sourceQuery.reset();
    killProcess();
    m_worker.reset(); // waits for what it does now, and the others may use that
    m_runner.reset();
    m_task.reset();
    m_build.reset();
}

// ---------------------------------------------------------------------------
// Compiler and system
// ---------------------------------------------------------------------------

auto CompilerManager::resolveCompilerBinary() const -> wxString {
    const wxString configured = m_ctx.getConfigManager().config().get_or("compiler.path", "");
    if (configured.IsEmpty()) {
        return {};
    }
    wxFileName path(configured);
    path.MakeAbsolute(toWxString(m_ctx.getConfigManager().getAppDir()));
    auto resolved = path.GetFullPath();
    if (resolved.IsEmpty() || !wxIsExecutable(resolved)) {
        return {};
    }
    return resolved;
}

auto CompilerManager::systemCommand(const ResolvedCompilerConfig& cfg) const -> wxString {
    // `-pp` stops after reading the source, so no other tool is needed, which may be
    // missing for another system. `-v` prints the system.
    auto arguments = CompileCommand::extractTargetFlags(cfg.compileCommand);
    const auto& config = m_ctx.getConfigManager();
    arguments.insert(arguments.end(), { "-v", "-pp", toWxString(config.getIdeDir() / "fbc-defines.bas") });
    auto question = cfg;
    question.compileCommand = "\"<$fbc>\" <$file>";
    return CompileCommand::makeProject(std::move(arguments)).build(question, config);
}

auto CompilerManager::findSystem(const ResolvedCompilerConfig& cfg) const -> const FbcSystemInfo* {
    const auto it = m_systems.find(systemCommand(cfg));
    return it != m_systems.end() ? &it->second : nullptr;
}

auto CompilerManager::getSystem(const ResolvedCompilerConfig& cfg) const -> FbcSystem {
    const auto* known = findSystem(cfg);
    return known != nullptr ? known->system : hostSystem();
}

auto CompilerManager::askSystem(const ResolvedCompilerConfig& cfg, std::function<void()> onDone) -> bool {
    const auto command = systemCommand(cfg);
    if (m_systems.contains(command)) {
        return false;
    }
    if (const auto it = m_systemQueries.find(command); it != m_systemQueries.end()) {
        it->second.waiting.push_back(std::move(onDone));
        return true;
    }
    const auto& config = m_ctx.getConfigManager();
    std::error_code ec;
    if (cfg.path.empty() || !wxIsExecutable(toWxString(config.getAppDir() / cfg.path)) || !std::filesystem::exists(config.getIdeDir() / "fbc-defines.bas", ec)) {
        return false;
    }

    m_systemQueries[command].waiting.push_back(std::move(onDone));
    const auto output = wxFileName::CreateTempFileName("fbide-fbdefs");
    auto* process = AsyncProcess::exec(
        command + " -o \"" + output + "\"", wxString {}, /*redirect*/ true,
        [this, command, output](const ProcessResult& result) {
            wxRemoveFile(output);
            m_systemQueries[command].process = nullptr;
            m_systems[command] = {
                .system = parseFbcSystem(result.output).value_or(hostSystem()),
                .defines = parseFbcDefines(result.output),
                .version = parseFbcVersion(result.output),
            };
            // Later, as those who wait may start another process, or show a dialog.
            m_ctx.getUIManager().CallAfter([this, command] {
                const auto query = m_systemQueries.extract(command);
                for (const auto& done : query.mapped().waiting) {
                    done();
                }
            });
        }
    );
    m_systemQueries[command].process = process; // null when it could not be started
    return true;
}

namespace {
/// Open the Settings dialog at a compiler deep-link target (page +
/// optional "<slug>/<field>").
void openCompilerSettings(Context& ctx, const wxString& target) {
    SettingsDialog settings(ctx.getUIManager().getMainFrame(), ctx);
    settings.create(target);
    settings.ShowModal();
}
} // namespace

void CompilerManager::checkCompilerOnStartup() const {
    auto& configManager = m_ctx.getConfigManager();
    auto& config = configManager.config();

    if (config.get_or("alerts.ignore.missingCompilerBinary", false)) {
        return;
    }
    if (!resolveCompilerBinary().IsEmpty()) {
        return;
    }

    wxRichMessageDialog dlg(
        m_ctx.getUIManager().getMainFrame(),
        m_ctx.tr("messages.missingCompilerMessage"),
        m_ctx.tr("messages.missingCompilerTitle"),
        wxYES_NO | wxICON_WARNING
    );
    dlg.SetYesNoLabels(
        m_ctx.tr("messages.missingCompilerOpen"),
        m_ctx.tr("messages.missingCompilerSkip")
    );
    dlg.ShowCheckBox(m_ctx.tr("messages.dontShowAgain"));

    const auto answer = dlg.ShowModal();

    if (dlg.IsCheckBoxChecked()) {
        config["alerts"]["ignore"]["missingCompilerBinary"] = true;
        configManager.save(ConfigManager::Category::Config);
    }

    if (answer == wxID_YES) {
        openCompilerSettings(m_ctx, "compiler");
    }
}

void CompilerManager::detectCompilerOnFirstRunAsync(std::function<void(bool)> onDone) {
#ifdef __WXMSW__
    auto& configManager = m_ctx.getConfigManager();
    // First launch only — a later run already has a persisted [compiler] overlay.
    if (!configManager.isFirstRun()) {
        onDone(false);
        return;
    }
    m_detect = std::make_unique<FbcAsyncDetect>(
        configManager.getAppDir(), wxIsPlatform64Bit(),
        [this, onDone = std::move(onDone)](std::optional<Value> detected) {
            const bool configured = detected.has_value();
            if (configured) {
                // Install + persist exactly like the Settings-dialog auto-detect
                // path: replace the [compiler] subtree wholesale, refresh the
                // catalog/UI, and flush config so the choice survives the next
                // launch.
                auto& cfg = m_ctx.getConfigManager();
                cfg.config()["compiler"] = std::move(*detected);
                m_catalog->reload();
                refreshConfigurationCombo();
                cfg.save(ConfigManager::Category::Config);
            }
            onDone(configured);
            // Free the detector once this callback unwinds — it is the object
            // currently invoking us.
            wxTheApp->CallAfter([this] { m_detect.reset(); });
        }
    );
    m_detect->run();
#else
    onDone(false);
#endif
}

void CompilerManager::linkBundledHelpFile() const {
#ifdef __WXMSW__
    auto& configManager = m_ctx.getConfigManager();
    auto& config = configManager.config();

    // Respect an existing help file — only fill an empty one, never clobber
    // a path the user already set.
    if (!config.get_or("paths.helpFile", wxString {}).IsEmpty()) {
        return;
    }

    // The installer drops the FreeBASIC manual next to fbide.exe, named
    // FB-manual-<version>.chm. Match it by name alone — first one wins — and
    // wire it up as the help file. No version probing: whatever CHM shipped
    // with this build is the right one.
    const wxString appDir = toWxString(configManager.getAppDir());
    wxDir dir(appDir);
    wxString found;
    if (dir.IsOpened() && dir.GetFirst(&found, "FB-manual-*.chm", wxDIR_FILES)) {
        const wxFileName chm(appDir, found);
        config["paths"]["helpFile"] = toWxString(configManager.relative(toFsPath(chm.GetFullPath())));
    }
#endif
}

void CompilerManager::promptConfigure(const wxString& titleKey, const wxString& messageKey, const wxString& target) const {
    wxRichMessageDialog dlg(
        m_ctx.getUIManager().getMainFrame(),
        m_ctx.tr(messageKey),
        m_ctx.tr(titleKey),
        wxYES_NO | wxICON_WARNING
    );
    dlg.SetYesNoLabels(
        m_ctx.tr("messages.missingCompilerOpen"),
        m_ctx.tr("messages.missingCompilerSkip")
    );
    if (dlg.ShowModal() == wxID_YES) {
        openCompilerSettings(m_ctx, target);
    }
}

void CompilerManager::promptMissingCompiler() const {
    promptConfigure("messages.missingCompilerTitle", "messages.missingCompilerMessage", "compiler");
}

auto CompilerManager::ensureCompilable(const ResolvedCompilerConfig& cfg) const -> bool {
    // 1. fbc binary must be set and reachable. Resolve the (possibly
    //    relative) configured path against the IDE app dir the same way
    //    CompileCommand does before invoking it.
    const auto rawPath = toWxString(cfg.path);
    wxFileName fbc { rawPath };
    fbc.MakeAbsolute(toWxString(m_ctx.getConfigManager().getAppDir()));
    if (rawPath.IsEmpty() || !wxIsExecutable(fbc.GetFullPath())) {
        promptConfigure("messages.missingCompilerTitle", "messages.missingCompilerMessage", "compiler/" + cfg.slug + "/path");
        return false;
    }
    // 2. Compile-command template must be present.
    if (cfg.compileCommand.Strip(wxString::both).IsEmpty()) {
        promptConfigure("messages.missingCompileCommandTitle", "messages.missingCompileCommand", "compiler/" + cfg.slug + "/compileCommand");
        return false;
    }
    return true;
}

auto CompilerManager::ensureRunnable(const ResolvedCompilerConfig& cfg) const -> bool {
    if (cfg.runCommand.Strip(wxString::both).IsEmpty()) {
        promptConfigure("messages.missingRunCommandTitle", "messages.missingRunCommand", "compiler/" + cfg.slug + "/runCommand");
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Error navigation
// ---------------------------------------------------------------------------

void CompilerManager::goToError(const int line, const wxString& fileName) const {
    auto& workspace = m_ctx.getWorkspaceManager();

    auto* doc = [&] -> Document* {
        if (wxFileNameFromPath(fileName) == BuildTask::TEMPNAME) {
            // FBIDETEMP only makes sense while a quick-run is in flight —
            // map it back to the document it was made from so the user
            // navigates into the buffer they typed, not a temp file.
            return m_task != nullptr && m_task->isQuickRun() ? m_task->getDocument() : nullptr;
        }
        return workspace.openFile(toFsPath(fileName));
    }();
    if (doc == nullptr) {
        return;
    }

    m_ctx.getDocumentManager().setActive(doc);
    doc->getEditor()->navigateToLine(line);
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

auto CompilerManager::getActiveProject(const ProjectBase::Capability action) const -> ProjectBase* {
    if (m_waitingToBuild || m_build != nullptr || (m_task && m_task->isRunning()) || (m_runner && m_runner->isRunning())) {
        return nullptr;
    }
    auto* project = m_ctx.getWorkspaceManager().getActiveProject();
    return project != nullptr && (project->getCapabilities() & +action) != 0 ? project : nullptr;
}

auto CompilerManager::waitForSystem(const Project& project, std::function<void()> then) -> bool {
    const auto activeId = [this] {
        const auto* active = m_ctx.getWorkspaceManager().getActiveProject();
        return active != nullptr ? active->getId() : ProjectBase::Id {};
    };
    const bool asked = askSystem(project.getCompilerConfig(nullptr), [this, id = project.getId(), then = std::move(then), activeId, before = activeId()] {
        if (m_waitingToBuild != id) {
            return; // stopped
        }
        endWaiting();
        if (activeId() == before) {
            then();
        }
    });
    if (asked) {
        m_waitingToBuild = project.getId();
        m_ctx.getUIManager().setCompilerState(UIState::Compiling);
        m_ctx.getUIManager().getMainFrame()->SetStatusText(m_ctx.tr("status.compiling"));
    }
    return !asked;
}

auto CompilerManager::hasSourceOptions(const Project* project) -> bool {
    return project->getSourceOptions() != nullptr;
}

auto CompilerManager::hasCmdline(const ResolvedCompilerConfig& cfg) const -> bool {
    const auto* known = findSystem(cfg);
    return known == nullptr || knowsCmdline(known->version);
}

void CompilerManager::waitForSourceOptions(const Project& project, std::vector<const Project*> projects, std::function<void()> then) {
    const auto activeId = [this] {
        const auto* active = m_ctx.getWorkspaceManager().getActiveProject();
        return active != nullptr ? active->getId() : ProjectBase::Id {};
    };
    m_waitingToBuild = project.getId();
    m_ctx.getUIManager().setCompilerState(UIState::Compiling);
    m_ctx.getUIManager().getMainFrame()->SetStatusText(m_ctx.tr("status.compiling"));
    askSourceOptions(project, std::move(projects), [this, id = project.getId(), then = std::move(then), activeId, before = activeId()] {
        if (m_waitingToBuild != id) {
            return; // stopped
        }
        endWaiting();
        if (activeId() == before) {
            then();
        }
    });
}

void CompilerManager::askSourceOptions(const Project& project, std::vector<const Project*> projects, std::function<void()> then) {
    m_sourceQuery.reset();
    while (!projects.empty()) {
        const auto* asked = projects.back();
        projects.pop_back();
        const auto* main = asked->getMainFile(asked->getModules());
        const auto& cfg = asked->getCompilerConfig(nullptr);
        const bool canAsk = main != nullptr && hasCmdline(cfg) && !cfg.path.empty() && !cfg.compileCommand.empty();
        if (!canAsk || !asked->mentionsCmdline()) {
            asked->setSourceOptions({});
            continue;
        }
        // The dependencies are held, as another build could load them again. They go on being the same until then.
        const auto onAnswer = [this, asked, id = project.getId(), root = &project, held = project.getDependencies(), rest = std::move(projects),
                                  then = std::move(then)](SourceOptions options) mutable {
            if (!isOpen(*root, id)) {
                return;
            }
            asked->setSourceOptions(std::move(options));
            // Later, as who waits may start another process, or show a dialog. This holds the query, as a newer
            // one could get its address otherwise, and would be taken for it.
            m_ctx.getUIManager().CallAfter([this, query = m_sourceQuery, root, id, held, rest = std::move(rest), then = std::move(then)] {
                if (m_sourceQuery == query && isOpen(*root, id)) {
                    askSourceOptions(*root, rest, then);
                }
            });
        };
        m_sourceQuery = std::make_shared<SourceQuery>();
        m_sourceQuery->start(*asked, *main, getSystem(cfg), m_ctx.getConfigManager(), onAnswer);
        return;
    }
    then();
}

void CompilerManager::refreshSourceOptions(const Project& project, std::function<void()> onChange) {
    if (m_waitingToBuild || m_build != nullptr) {
        return; // a build asks itself
    }
    const auto& before = project.getKnownSourceOptions();
    askSourceOptions(project, { &project }, [this, &project, before, onChange = std::move(onChange)] {
        if (project.getKnownSourceOptions() != before) {
            m_ctx.getUIManager().syncBuildCommands(); // a library can't be run
            onChange();
        }
    });
}

auto CompilerManager::ensureMake(const std::vector<const Project*>& projects) const -> std::optional<std::filesystem::path> {
    const bool isNeeded = std::ranges::any_of(projects, [](const Project* project) {
        return project->getBuildSettings().method == BuildSettings::Method::Makefile;
    });
    if (!isNeeded) {
        return std::filesystem::path {};
    }
    if (auto make = findMake(m_ctx.getConfigManager()); !make.empty()) {
        return make;
    }
    promptConfigure("project.build.make.notFoundTitle", "project.build.make.notFound", "compiler/" + wxString(kMakeField));
    return std::nullopt;
}

auto CompilerManager::endWaiting() -> bool {
    if (!m_waitingToBuild) {
        return false;
    }
    m_waitingToBuild.reset();
    m_ctx.getUIManager().setCompilerState(UIState::None);
    m_ctx.getUIManager().getMainFrame()->SetStatusText(wxEmptyString);
    return true;
}

auto CompilerManager::checkFlags(const Project& project) const -> bool {
    const auto& settings = project.getBuildSettings();
    if (settings.method == BuildSettings::Method::Makefile) {
        return true; // not used
    }
    std::vector flags { settings.defaults.flags };
    std::ranges::transform(settings.targets, std::back_inserter(flags), [](const BuildTarget& target) { return target.settings.flags; });
    for (const auto& text : flags) {
        if (const auto problem = describeRefusedFlag(text, m_ctx.getConfigManager().locale()); !problem.empty()) {
            showBuildProblem(project, problem);
            return false;
        }
    }
    return true;
}

auto CompilerManager::isReadable(const Project& project, const wxString& unreadable) const -> bool {
    if (!unreadable.empty()) {
        showBuildProblem(project, wxString::Format(m_ctx.tr("project.build.unreadable"), unreadable));
    }
    return unreadable.empty();
}

auto CompilerManager::ensureMainFiles(Project& built, const std::vector<const Project*>& projects) const -> bool {
    return std::ranges::all_of(projects, [&](const Project* project) {
        const auto modules = project->getModules();
        const auto& settings = project->getBuildSettings();
        // A dynamic library has one too, but for that any will do, unless fbc gets only this one.
        const bool isNeeded = settings.method == BuildSettings::Method::MainFile
                           || (Project::usesMainFile(settings) && settings.type == BuildSettings::OutputType::Executable);
        if (!isNeeded || modules.empty() || project->getMainFile(modules) != nullptr) {
            return true;
        }
        if (project == &built) {
            return askMainFile(built, modules);
        }
        showBuildProblem(*project, m_ctx.tr("project.build.noMainFile"));
        return false;
    });
}

auto CompilerManager::findSources(const Project& project, const bool mayBeOneCall) const -> std::optional<ProjectSources> {
    ProjectSources sources { .modules = project.getModules() };
    const auto& modules = sources.modules;
    if (modules.empty()) {
        showBuildProblem(project, m_ctx.tr("project.build.noModules"));
        return std::nullopt;
    }
    const auto& settings = project.getBuildSettings();
    sources.isOneCall = settings.isSingleCall() || (mayBeOneCall && modules.size() == 1);

    const bool isMainFileOnly = settings.method == BuildSettings::Method::MainFile;
    const auto type = project.getOutputType();
    auto& main = sources.main;
    main = project.getMainFile(modules);
    if (main == nullptr && (isMainFileOnly || type == BuildSettings::OutputType::Executable)) {
        showBuildProblem(project, m_ctx.tr("project.build.noMainFile")); // a command has changed the files
        return std::nullopt;
    }
    if (main == nullptr && type == BuildSettings::OutputType::DynamicLibrary) {
        main = modules.front(); // for fbc it is the first one, and there is no program to start
    }
    if (main != nullptr && sources.isOneCall && !isMainFileOnly) {
        if (const auto* clash = findNameClash(modules, *main)) {
            showBuildProblem(project, wxString::Format(m_ctx.tr("project.build.sameName"), project.getRelativePath(*clash), project.getRelativePath(*main)));
            return std::nullopt;
        }
    }
    return sources;
}

auto CompilerManager::lockBuild(const std::vector<const Project*>& projects) const -> std::vector<std::unique_ptr<wxSingleInstanceChecker>> {
    std::vector<std::unique_ptr<wxSingleInstanceChecker>> locks;
    std::unordered_set<wxString> folders;
    for (const auto* project : projects) {
        const auto folder = project->getBuildFolder();
        if (!folders.insert(pathKey(folder)).second) {
            continue; // projects in one folder can share it
        }
        locks.push_back(lockBuildFolder(folder));
        if (locks.back() == nullptr) {
            showBuildProblem(*project, m_ctx.tr("project.build.locked"));
            return {};
        }
    }
    return locks;
}

auto CompilerManager::getProcessCount() const -> std::size_t {
    const auto chosen = m_ctx.getConfigManager().config().get_or(kProcessesKey, 0);
    return chosen > 0 ? static_cast<std::size_t>(chosen) : defaultProcessCount();
}

auto CompilerManager::defaultProcessCount() -> unsigned {
    return std::max(1U, std::thread::hardware_concurrency()); // 0 when unknown
}

auto CompilerManager::askMainFile(Project& project, const std::vector<const Project::Node*>& modules) const -> bool {
    wxArrayString names;
    for (const auto* module : modules) {
        names.Add(toWxString(module->path.lexically_relative(project.getRoot()->path)));
    }
    wxSingleChoiceDialog dlg(
        m_ctx.getUIManager().getMainFrame(),
        m_ctx.tr("project.build.chooseMain"),
        m_ctx.tr("project.build.title"),
        names
    );
    const auto id = project.getId();
    if (dlg.ShowModal() != wxID_OK || !isOpen(project, id)) {
        return false;
    }
    project.setMainFile(modules[static_cast<std::size_t>(dlg.GetSelection())]);
    return true;
}

auto CompilerManager::isOpen(const Project& project, const ProjectBase::Id id) const -> bool {
    // The id, as a project that is opened later may get the same address.
    return m_ctx.getWorkspaceManager().contains(&project) && project.getId() == id;
}

void CompilerManager::showBuildProblem(const wxString& message) const {
    wxMessageBox(message, m_ctx.tr("project.build.title"), wxICON_EXCLAMATION | wxOK, m_ctx.getUIManager().getMainFrame());
}

void CompilerManager::showBuildProblem(const Project& project, const wxString& message) const {
    const bool isChosenOne = m_ctx.getWorkspaceManager().getProjectToBuild() == &project;
    showBuildProblem(isChosenOne ? message : project.getName() + ":\n\n" + message);
}

auto CompilerManager::ensureSaved(Document& doc) const -> bool {
    if (!doc.isModified()) {
        // An unmodified, untitled document hasn't been saved at all
        // — that's still a blocker for compile.
        return !doc.isNew();
    }

    const auto res = wxMessageBox(
        m_ctx.tr("messages.saveFile"),
        m_ctx.tr("messages.saveFileTitle"),
        wxICON_EXCLAMATION | wxYES_NO
    );
    if (res != wxYES) {
        return false;
    }
    return m_ctx.getDocumentManager().saveFile(doc);
}

auto CompilerManager::ensureSaved(const Project& project) const -> bool {
    auto& docManager = m_ctx.getDocumentManager();
    // Also those of no project, as the build may use them: an include, or a source that a command compiles.
    auto docs = docManager.documentsInTabOrder();
    std::erase_if(docs, [](const Document* doc) { return doc->isNew() || !doc->isModified(); });
    if (docs.empty()) {
        return true;
    }

    const auto id = project.getId();
    auto& configManager = m_ctx.getConfigManager();
    if (!configManager.config().get_or("alerts.ignore.saveProjectFiles", false)) {
        wxRichMessageDialog dlg(
            m_ctx.getUIManager().getMainFrame(),
            m_ctx.tr("project.build.save"),
            m_ctx.tr("project.build.title"),
            wxYES_NO | wxICON_QUESTION
        );
        dlg.ShowCheckBox(m_ctx.tr("messages.dontShowAgain"));
        if (dlg.ShowModal() != wxID_YES) {
            return false;
        }
        if (dlg.IsCheckBoxChecked()) {
            configManager.config()["alerts"]["ignore"]["saveProjectFiles"] = true;
            configManager.save(ConfigManager::Category::Config);
        }
        if (!isOpen(project, id)) {
            return false; // `docs` are gone with it
        }
    }
    return docManager.saveFiles(docs) && isOpen(project, id);
}

// ---------------------------------------------------------------------------
// Toolbar comboboxes
// ---------------------------------------------------------------------------

namespace {
/// A dropdown for the toolbar. `choose` gets the index of the entry that the user picks.
auto makeCombo(wxAuiToolBar* parent, std::function<void(std::size_t)> choose) -> wxComboBox* {
    // wxCB_READONLY: user can only pick from the list, never type.
    // Fixed width keeps the toolbar layout predictable.
    constexpr int kWidth = 160;
    auto* combo = make_unowned<wxComboBox>(
        parent, wxID_ANY, wxString {},
        wxDefaultPosition, wxSize(kWidth, -1),
        wxArrayString {}, wxCB_READONLY
    )
                      .get();
    combo->Bind(wxEVT_COMBOBOX, [choose = std::move(choose)](const wxCommandEvent& event) {
        choose(static_cast<std::size_t>(event.GetSelection()));
    });
    return combo;
}

/// Show `labels` in `combo`, with the one at `selection` chosen. Changes the entries only when they
/// differ, as this can come from the event that the user has just picked one.
void fillCombo(wxComboBox* combo, const wxArrayString& labels, const int selection) {
    if (combo == nullptr) {
        return;
    }
    if (combo->GetStrings() != labels) {
        combo->Set(labels);
    }
    if (combo->GetSelection() != selection) {
        combo->SetSelection(selection);
    }
}

void destroyCombo(wxComboBox*& combo) {
    if (combo == nullptr) {
        return;
    }
    // Drop the hosting toolbar's item first so it isn't left pointing at
    // a dead widget, then destroy the combobox (a child of the toolbar).
    if (auto* tb = wxDynamicCast(combo->GetParent(), wxAuiToolBar)) {
        tb->DeleteTool(combo->GetId());
        tb->Fit();
    }
    combo->Destroy();
    combo = nullptr;
}
} // namespace

auto CompilerManager::createConfigurationCombo(wxAuiToolBar* parent) -> wxComboBox* {
    m_configCombo = makeCombo(parent, [this](const std::size_t index) { choose(index); });
    // Sync to the remembered active document: disabled with no selection
    // when there's nothing to compile (e.g. at first build), enabled
    // and selected when the toolbar is rebuilt while there is.
    onActiveDocumentChanged(m_lastActiveDoc);
    return m_configCombo;
}

auto CompilerManager::createProjectCombo(wxAuiToolBar* parent) -> wxComboBox* {
    m_projectCombo = makeCombo(parent, [this](const std::size_t index) {
        auto& workspace = m_ctx.getWorkspaceManager();
        if (const auto projects = workspace.getProjects(); index < projects.size()) {
            workspace.setProjectToBuild(*projects[index]);
        }
    });
    m_projectCombo->SetToolTip(m_ctx.tr("commands.configuration.project"));
    onActiveDocumentChanged(m_lastActiveDoc);
    return m_projectCombo;
}

void CompilerManager::destroyCombos() {
    destroyCombo(m_projectCombo);
    destroyCombo(m_configCombo);
}

void CompilerManager::refreshConfigurationCombo() {
    onActiveDocumentChanged(m_lastActiveDoc);
    // Delegate the create/destroy decision to UIManager: combobox or
    // status-bar field are both surfaces it owns and may need to add or
    // drop depending on the new catalog state.
    m_ctx.getUIManager().refreshConfigurationDisplay();
    m_ctx.getDocumentManager().refreshIntellisenseConfig();
}

auto CompilerManager::configurationProject() const -> ProjectBase* {
    if (auto* project = m_ctx.getWorkspaceManager().getProjectToBuild(); project != nullptr) {
        return project;
    }
    // Every standalone document belongs to the shared ephemeral project, also one
    // that isn't FreeBASIC. There is nothing to choose for that.
    return m_lastActiveDoc != nullptr && m_lastActiveDoc->getType() == DocumentType::FreeBASIC ? m_lastActiveDoc->getProject() : nullptr;
}

void CompilerManager::onActiveDocumentChanged(Document* doc) {
    m_lastActiveDoc = doc;
    const auto& workspace = m_ctx.getWorkspaceManager();
    const auto projects = workspace.getProjects();
    wxArrayString names;
    for (const auto* project : projects) {
        names.Add(project->getName());
    }
    const auto toBuild = std::ranges::find(projects, workspace.getProjectToBuild());
    fillCombo(m_projectCombo, names, toBuild != projects.end() ? static_cast<int>(toBuild - projects.begin()) : wxNOT_FOUND);

    if (m_configCombo != nullptr) {
        wxArrayString labels;
        int selection = wxNOT_FOUND;
        for (const auto& choice : getChoices()) {
            if (choice.selected) {
                selection = static_cast<int>(labels.size());
            }
            labels.Add(choice.label);
        }
        fillCombo(m_configCombo, labels, selection);
        m_configCombo->Enable(!labels.empty());
        const auto* project = configurationProject();
        const bool hasTargets = project != nullptr && !project->isEphemeral();
        m_configCombo->SetToolTip(m_ctx.tr(hasTargets ? "commands.configuration.target" : "commands.configuration.help"));
    }
    pushStatusBarLabel();
}

void CompilerManager::pushStatusBarLabel() const {
    m_ctx.getUIManager().getStatusBar().refreshConfigurationField();
}

auto CompilerManager::getChoices() const -> std::vector<Choice> {
    const auto* project = configurationProject();
    if (project == nullptr) {
        return {};
    }
    std::vector<Choice> choices;
    if (!project->isEphemeral()) {
        const auto& whole = static_cast<const Project&>(*project);
        const auto* chosen = whole.getTarget();
        choices.push_back({ .label = m_ctx.tr("project.settings.targets.default"), .value = BuildTarget::Id {}, .selected = chosen == nullptr });
        for (const auto& target : whole.getBuildSettings().targets) {
            choices.push_back({ .label = target.name, .value = target.id, .selected = &target == chosen });
        }
        return choices;
    }
    // A hidden configuration is listed while it is the selected one.
    const auto current = project->getCompilerConfig(m_lastActiveDoc).slug;
    for (const auto* cfg : m_catalog->menuConfigs(current)) {
        choices.push_back({ .label = cfg->displayName, .value = cfg->slug, .selected = cfg->slug == current });
    }
    return choices;
}

void CompilerManager::choose(const std::size_t index) const {
    const auto choices = getChoices();
    if (index >= choices.size()) {
        return;
    }
    auto* project = configurationProject();
    const auto store = Visitor {
        [&](const wxString& slug) {
            static_cast<EphemeralProject*>(project)->setConfigurationSlug(m_lastActiveDoc, m_catalog->normalizeForStorage(slug));
        },
        [&](const BuildTarget::Id target) {
            auto& whole = static_cast<Project&>(*project);
            auto options = whole.getOptions();
            options.target = target;
            whole.setOptions(std::move(options));
        },
    };
    std::visit(store, choices[index].value);
    pushStatusBarLabel();
    // Include folders and defines depend on it; re-evaluate them now, not on the
    // next edit.
    m_ctx.getDocumentManager().refreshIntellisenseConfig();
}

auto CompilerManager::configurationStatusLabel() const -> wxString {
    const auto choices = getChoices();
    const auto selected = std::ranges::find_if(choices, &Choice::selected);
    return selected != choices.end() ? selected->label : wxString {};
}

auto CompilerManager::buildConfigurationMenu() const -> std::unique_ptr<wxMenu> {
    auto menu = std::make_unique<wxMenu>();
    int id = kStatusMenuIdBase;
    for (const auto& choice : getChoices()) {
        menu->AppendRadioItem(id++, wxControl::EscapeMnemonics(choice.label))->Check(choice.selected);
    }
    return menu;
}

void CompilerManager::applyConfigurationMenuSelection(const int menuId) const {
    choose(static_cast<std::size_t>(menuId - kStatusMenuIdBase));
}

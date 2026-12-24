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
        BuildCommands commands; ///< Those that the user has agreed to.
    };

    ProjectBase::Id project;     ///< The open one.
    Project::BuildInputs inputs; ///< To notice when they change during the build.
    bool run;                    ///< After the build.
    std::shared_ptr<const ProjectDependencies> dependencies;
    std::vector<std::unique_ptr<wxSingleInstanceChecker>> locks; ///< Of all parts, as they use what the others make.
    std::vector<Part> parts;                                     ///< In the order in which they are built. The last one is the open project.
    std::unordered_set<wxString> written;                        ///< For `planBuild`.
    BuildReport report;
    std::size_t current = 0;                   ///< Index in `parts`.
    bool stopped = false;                      ///< The user ended it, or closed the project.
    std::unique_ptr<CommandRunner> command {}; ///< The one before the build of a part, while it runs.
};

CompilerManager::CompilerManager(Context& ctx)
: m_ctx(ctx)
, m_catalog(std::make_unique<CompilerConfigCatalog>(ctx.getConfigManager())) {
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

void CompilerManager::build(const ProjectBase::Capability action) {
    auto* project = getActiveProject(action);
    if (project == nullptr) {
        return;
    }
    if (!project->isEphemeral()) {
        buildProject(static_cast<Project&>(*project), action);
        return;
    }
    auto* doc = m_ctx.getDocumentManager().getActive();
    if (!ensureSaved(*doc) || getActiveProject(action) != project) {
        // Saved under another name it may be no source any more, or belong to
        // the open project.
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

void CompilerManager::buildProject(Project& project, const ProjectBase::Capability action) {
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
    auto locks = lockBuild(projects);
    if (locks.empty()) {
        return;
    }
    std::vector<ProjectBuild::Part> parts;
    for (const auto* part : projects) {
        auto commands = BuildCommands::forProject(*part, system, m_ctx.getConfigManager());
        if (!mayRunCommands(project, *part, commands)) {
            return;
        }
        parts.push_back({ .project = part, .commands = std::move(commands) });
    }
    if (action == ProjectBase::Capability::Rebuild && !clean(project, system)) {
        return;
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
    buildNext();
}

void CompilerManager::buildNext() {
    auto& build = *m_build;
    const auto& part = build.parts[build.current];
    if (build.parts.size() > 1) {
        build.report.start();
        build.report.setProject(part.project->getName());
        m_ctx.getUIManager().getCompilerLog().add(part.project->getName(), toWxString(part.project->getProjectFile()));
    }
    if (part.commands.before.empty() || build.stopped) {
        continueBuild();
        return;
    }
    build.report.start();
    build.command = std::make_unique<CommandRunner>(
        m_ctx, build.report, CommandRunner::When::Before, [this](const wxString& failure) {
            m_build->command.reset();
            if (failure.empty()) {
                continueBuild();
            } else {
                failBuild(failure);
            }
        }
    );
    build.command->start(part.commands);
}

void CompilerManager::failBuild(const wxString& status) {
    m_ctx.getUIManager().getCompilerLog().add(CompilerLogSection::CompileResult, m_ctx.tr("dialogs.log.failureMessage"));
    endBuild(status);
}

void CompilerManager::endBuild(const wxString& status) {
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

auto CompilerManager::mayRunCommands(const Project& open, const Project& project, const BuildCommands& commands) const -> bool {
    if (commands.empty()) {
        return true;
    }
#ifdef __WXMSW__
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
    const auto store = m_ctx.getConfigManager().agreedCommandsPath();
    const auto file = project.getProjectFile();
    const auto texts = commands.textsToAgree();
    if (isAgreed(store, file, texts)) {
        return true;
    }
    const auto id = open.getId();
    if (!askToRunCommands(m_ctx, project, commands) || !isOpen(open, id)) {
        return false;
    }
    rememberAgreed(store, file, texts);
    return true;
}

void CompilerManager::continueBuild() {
    auto& build = *m_build;
    // While others were built, or a command ran, the user may have closed the project or chosen another target.
    auto* open = m_ctx.getWorkspaceManager().getProject();
    if (build.stopped || open == nullptr || open->getId() != build.project) {
        failBuild(build.report.summary(m_ctx.tr("project.build.stopped"), true));
        return;
    }
    if (open->getBuildInputs() != build.inputs) {
        const auto status = build.report.summary(m_ctx.tr("project.build.stopped"));
        build.report.addMessages({ { .severity = FbcSeverity::Error, .text = m_ctx.tr("project.build.settingsChanged") } });
        failBuild(status);
        return;
    }

    auto& [projectPointer, commands] = build.parts[build.current];
    const auto& project = *projectPointer;
    const bool isLast = build.current + 1 == build.parts.size();
    const auto& cfg = project.getCompilerConfig(nullptr);
    const auto system = getSystem(cfg);
    const bool mayBeOneCall = build.parts.size() == 1; // else nothing would ever be up to date
    const auto sources = findSources(project, mayBeOneCall);
    if (!sources) {
        endBuild({});
        return;
    }

    if (sources->isOneCall) {
        auto job = CompileJob::forProject(project, sources->modules, sources->main, system);
        if (!isReadable(project, job.command.findUnreadable())) {
            endBuild({});
            return;
        }
        job.started = startOneCall(job.buildFolder);
        job.commands = std::move(commands);
        m_task = std::make_unique<BuildTask>(m_ctx, *open, nullptr);
        m_task->take(build.report, isLast, [this](const bool success) { onProjectBuilt(success); });
        if (build.run && isLast) {
            m_task->compileAndRun(job, false);
        } else {
            m_task->compile(job);
        }
        return;
    }

    const auto recordFile = project.getBuildFolder() / BuildRecord::kFileName;
    auto record = BuildRecord::load(recordFile, project.getRoot()->path);
    auto plan = planBuild(project, sources->modules, sources->main, system, m_ctx.getConfigManager(), record, build.written);
    if (!isReadable(project, plan.unreadable)) {
        endBuild({});
        return;
    }
    if (isLast) {
        m_task = std::make_unique<BuildTask>(m_ctx, *open, nullptr);
        m_task->prepare(toWxString(project.getOutputPath(system)), toWxString(project.getRunDirectory(system)), build.run);
    }
    m_runner = std::make_unique<BuildRunner>(
        m_ctx,
        BuildRunner::Job {
            .plan = std::move(plan),
            .record = std::move(record),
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

void CompilerManager::clean() {
    auto* active = getActiveProject(ProjectBase::Capability::Rebuild);
    if (active == nullptr) {
        return;
    }
    auto& project = static_cast<Project&>(*active);
    if (!waitForSystem(project, [this] { clean(); })) { // the name of the output depends on it
        return;
    }
    if (const auto locks = lockBuild({ &project }); !locks.empty()) {
        clean(project, getSystem(project.getCompilerConfig(nullptr)));
    }
}

auto CompilerManager::clean(Project& project, const FbcSystem& system) const -> bool {
    project.setArtefact(nullptr, {});
    const auto result = cleanBuild(project, system);
    const auto name = [&](const std::filesystem::path& path) { return wxString::FromUTF8(shortName(path, project.getRoot()->path)); };
    if (!result.failed.empty()) {
        showBuildProblem(project, wxString::Format(m_ctx.tr("project.build.notDeleted"), name(result.failed)));
        return false;
    }
    m_ctx.getUIManager().getMainFrame()->SetStatusText(
        result.kept.empty() ? m_ctx.tr("project.build.cleaned") : wxString::Format(m_ctx.tr("project.build.cleanedExcept"), name(result.kept))
    );
    return true;
}

void CompilerManager::compileFile() {
    auto* active = getActiveProject(ProjectBase::Capability::CompileFile);
    if (active == nullptr || getActiveSource() == nullptr) {
        return;
    }
    auto& project = static_cast<Project&>(*active);
    if (!waitForSystem(project, [this] { compileFile(); })) {
        return;
    }
    project.refreshDependencies(); // the file may include some of theirs, or be one of theirs
    // Its own project has the settings for it.
    const auto& workspace = m_ctx.getWorkspaceManager();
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
    }
    const bool isCompiled = m_task != nullptr && m_task->isCompiling() && m_task->getProject() == &project; // one file
    if (isCompiled || (m_build != nullptr && m_build->project == project.getId())) {
        killProcess();
    }
}

void CompilerManager::shutDown() {
    killProcess();
    m_runner.reset();
    m_task.reset();
    m_build.reset();
}

// ---------------------------------------------------------------------------
// Compiler log
// ---------------------------------------------------------------------------

void CompilerManager::showCompilerLog() const {
    auto& log = m_ctx.getUIManager().getCompilerLog();
    log.Show();
    log.Raise();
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
    const bool asked = askSystem(project.getCompilerConfig(nullptr), [this, id = project.getId(), then = std::move(then)] {
        if (m_waitingToBuild != id) {
            return; // stopped
        }
        endWaiting();
        if (const auto* active = m_ctx.getWorkspaceManager().getActiveProject(); active != nullptr && active->getId() == id) {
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

auto CompilerManager::ensureMainFiles(Project& open, const std::vector<const Project*>& projects) const -> bool {
    return std::ranges::all_of(projects, [&](const Project* project) {
        const auto modules = project->getModules();
        const bool isKnown = project->getBuildSettings().type != BuildSettings::OutputType::Executable || project->getMainFile(modules) != nullptr;
        if (isKnown || modules.empty()) {
            return true;
        }
        if (project == &open) {
            return askMainFile(open, modules);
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
    sources.isOneCall = project.getBuildSettings().oneCall || (mayBeOneCall && modules.size() == 1);

    const auto type = project.getBuildSettings().type;
    auto& main = sources.main;
    main = project.getMainFile(modules);
    if (main == nullptr && type == BuildSettings::OutputType::Executable) {
        showBuildProblem(project, m_ctx.tr("project.build.noMainFile")); // a command has changed the files
        return std::nullopt;
    }
    if (main == nullptr && type == BuildSettings::OutputType::DynamicLibrary) {
        main = modules.front(); // for fbc it is the first one, and there is no program to start
    }
    if (main != nullptr && sources.isOneCall) {
        if (const auto* clash = findNameClash(modules, *main)) {
            showBuildProblem(project, wxString::Format(m_ctx.tr("project.build.sameName"), project.getRelativePath(*clash), project.getRelativePath(*main)));
            return std::nullopt;
        }
    }

    std::error_code ec;
    const auto system = getSystem(project.getCompilerConfig(nullptr));
    const auto folder = project.getOutputPath(system).parent_path();
    std::filesystem::create_directories(folder, ec);
    if (ec) {
        showBuildProblem(project, wxString::Format(m_ctx.tr("project.build.outputFolder"), toWxString(folder)));
        return std::nullopt;
    }
    // Before the command after the build, which may run the program.
    if (const auto failed = copyUsedLibraries(project, system); !failed.empty()) {
        showBuildProblem(project, wxString::Format(m_ctx.tr("project.build.notCopied"), toWxString(failed), toWxString(folder)));
        return std::nullopt;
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
    return m_ctx.getWorkspaceManager().getProject() == &project && project.getId() == id;
}

void CompilerManager::showBuildProblem(const wxString& message) const {
    wxMessageBox(message, m_ctx.tr("project.build.title"), wxICON_EXCLAMATION | wxOK, m_ctx.getUIManager().getMainFrame());
}

void CompilerManager::showBuildProblem(const Project& project, const wxString& message) const {
    const bool isOpenOne = m_ctx.getWorkspaceManager().getProject() == &project;
    showBuildProblem(isOpenOne ? message : project.getName() + ":\n\n" + message);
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
    auto docs = docManager.documentsInTabOrder();
    std::erase_if(docs, [&](const Document* doc) {
        // A file that was added to another one outside FBIde is a standalone one here.
        const bool isPart = doc->getNode() != nullptr || (!doc->isNew() && std::ranges::any_of(project.getDependencies()->projects, [doc](const auto& other) {
            return other->findByPath(doc->getFilePath()) != nullptr;
        }));
        return !isPart || !doc->isModified();
    });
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
// Toolbar combobox
// ---------------------------------------------------------------------------

auto CompilerManager::createConfigurationCombo(wxAuiToolBar* parent) -> wxComboBox* {
    // wxCB_READONLY: user can only pick from the list, never type.
    // Fixed width keeps the toolbar layout predictable.
    constexpr int kWidth = 160;
    m_configCombo = make_unowned<wxComboBox>(
        parent, wxID_ANY, wxString {},
        wxDefaultPosition, wxSize(kWidth, -1),
        wxArrayString {}, wxCB_READONLY
    )
                        .get();
    m_configCombo->Bind(wxEVT_COMBOBOX, [this](const wxCommandEvent& event) {
        choose(static_cast<std::size_t>(event.GetSelection()));
    });
    // Sync to the remembered active document: disabled with no selection
    // when there's nothing to compile (e.g. at first build), enabled
    // and selected when the toolbar is rebuilt while there is.
    onActiveDocumentChanged(m_lastActiveDoc);
    return m_configCombo;
}

void CompilerManager::destroyConfigurationCombo() {
    if (m_configCombo == nullptr) {
        return;
    }
    // Drop the hosting toolbar's item first so it isn't left pointing at
    // a dead widget, then destroy the combobox (a child of the toolbar).
    if (auto* tb = wxDynamicCast(m_configCombo->GetParent(), wxAuiToolBar)) {
        tb->DeleteTool(m_configCombo->GetId());
        tb->Fit();
    }
    m_configCombo->Destroy();
    m_configCombo = nullptr;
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
    if (m_lastActiveDoc == nullptr) {
        return m_ctx.getWorkspaceManager().getProject();
    }
    auto* project = m_lastActiveDoc->getProject();
    // Every standalone document now belongs to the shared ephemeral project,
    // so a non-FreeBASIC one still reports a (non-null) project. Gate on the
    // document type, not project != null, or the configuration combobox /
    // status-bar selector would leak onto non-FB standalone files.
    if (project != nullptr && project->isEphemeral() && m_lastActiveDoc->getType() != DocumentType::FreeBASIC) {
        return nullptr;
    }
    return project != nullptr && !project->isEphemeral() ? m_ctx.getWorkspaceManager().getProject() : project;
}

void CompilerManager::onActiveDocumentChanged(Document* doc) {
    m_lastActiveDoc = doc;
    if (m_configCombo != nullptr) {
        const auto choices = getChoices();
        m_configCombo->Clear();
        for (const auto& choice : choices) {
            const auto index = m_configCombo->Append(choice.label);
            if (choice.selected) {
                m_configCombo->SetSelection(index);
            }
        }
        m_configCombo->Enable(!choices.empty());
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

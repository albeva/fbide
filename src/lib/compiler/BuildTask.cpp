//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "BuildTask.hpp"
#include "BuildPlan.hpp"
#include "CompilerManager.hpp"
#include "RunCommand.hpp"
#include "app/Context.hpp"
#include "config/ConfigManager.hpp"
#include "document/Document.hpp"
#include "document/DocumentManager.hpp"
#include "document/DocumentPath.hpp"
#include "ui/CompilerLog.hpp"
#include "ui/UIManager.hpp"
#include "workspace/WorkspaceManager.hpp"
using namespace fbide;

// ---------------------------------------------------------------------------
// Compile job
// ---------------------------------------------------------------------------

auto CompileJob::forFile(const wxString& source) -> CompileJob {
    wxFileName exe(source);
    const auto ext = exe.GetExt().Lower();
    if (ext == "bas" || ext == "bi") {
#ifdef __WXMSW__
        exe.SetExt("exe");
#else
        exe.SetExt("");
#endif
    }
    return {
        .command = CompileCommand::makeDefault(source),
        .directory = wxPathOnly(source),
        .output = exe.GetFullPath(),
        .runDirectory = wxPathOnly(source),
    };
}

auto fbide::makeOutputArguments(const Project& project, const FbcSystem& system) -> std::vector<wxString> {
    std::vector<wxString> arguments;
    switch (project.getOutputType()) {
    case BuildSettings::OutputType::Executable:
        break;
    case BuildSettings::OutputType::StaticLibrary:
        arguments.emplace_back("-lib");
        break;
    case BuildSettings::OutputType::DynamicLibrary:
        arguments.emplace_back("-dll");
        break;
    }
    arguments.emplace_back("-x");
    arguments.push_back(makePathArgument(project.getOutputPath(system), project.getRoot()->path));
    std::ranges::move(makeArguments(project.getTargetSettings(system), system.family), std::back_inserter(arguments));

    const auto& root = project.getRoot()->path;
    const auto used = project.getUsedLibraries(system);
    for (const auto& file : used.linked) {
        if (const auto extension = file.extension(); extension != ".so" && extension != ".dylib") {
            arguments.push_back(makePathArgument(file, root));
            continue;
        }
        // fbc refuses such a file, and only takes its name without `lib`.
        arguments.insert(arguments.end(), { "-p", makePathArgument(file.parent_path(), root), "-l", toWxString(file.stem()).Mid(3) });
    }
    for (const auto& folder : used.folders) {
        arguments.insert(arguments.end(), { "-p", makePathArgument(folder, root) });
    }
    const bool isUnix = system.family == FbcSystem::Family::Linux || system.family == FbcSystem::Family::FreeBSD;
    if (isUnix && !used.dynamic.empty()) {
        // Unlike Windows, these don't search the folder of the program without being told to.
        arguments.insert(arguments.end(), { "-Wl", "-rpath=$ORIGIN" });
    }
    return arguments;
}

auto fbide::prepareOutputFolder(const std::filesystem::path& folder, const std::vector<std::filesystem::path>& libraries) -> std::filesystem::path {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(folder, ec);
    if (ec) {
        return folder;
    }
    for (const auto& library : libraries) {
        const auto copy = folder / library.filename();
        if (samePath(copy, library)) {
            continue;
        }
        const auto size = FileState::of(library).size;
        if (size != 0 && size == FileState::of(copy).size && hashFile(library) == hashFile(copy)) {
            continue;
        }
        fs::copy_file(library, copy, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            return library;
        }
        // Not every system does it. With a time from this build, the next one could not tell whether it changed.
        fs::last_write_time(copy, fs::last_write_time(library, ec), ec);
    }
    return {};
}

auto fbide::findWrittenFiles(const std::vector<const Project*>& projects, const FbcSystem& system) -> std::vector<WrittenFile> {
    std::vector<WrittenFile> files;
    for (const auto* project : projects) {
        for (const auto& file : { project->getOutputPath(system), project->getImportLibraryPath(system) }) {
            if (!file.empty()) {
                files.push_back({ .project = project, .path = file });
            }
        }
    }
    for (const auto* user : projects) {
        const auto folder = user->getOutputPath(system).parent_path();
        for (const auto& library : user->getUsedLibraries(system).dynamic) {
            const auto owner = std::ranges::find_if(files, [&](const WrittenFile& file) { return samePath(file.path, library); });
            files.push_back({ .project = owner->project, .path = folder / library.filename() });
        }
    }
    return files;
}

auto fbide::findClash(const std::vector<WrittenFile>& files) -> std::optional<std::pair<WrittenFile, WrittenFile>> {
    std::unordered_map<wxString, const WrittenFile*> seen;
    for (const auto& file : files) {
        const auto* first = seen.try_emplace(spellingKey(file.path), &file).first->second;
        if (first->project != file.project) {
            return std::pair { *first, file };
        }
    }
    return std::nullopt;
}

auto CompileJob::forProject(
    const Project& project, std::vector<const Project::Node*> modules, const Project::Node* main, const FbcSystem& system,
    const std::vector<wxString>& options
) -> CompileJob {
    if (const auto it = std::ranges::find(modules, main); it != modules.end()) {
        std::rotate(modules.begin(), it, std::next(it));
    }

    const auto& root = project.getRoot()->path;
    auto arguments = makeOutputArguments(project, system);
    std::ranges::copy(options, std::back_inserter(arguments));
    if (project.getBuildSettings().method == BuildSettings::Method::MainFile) {
        modules = { main };
    } else {
        // fbc would take one that the source adds twice.
        std::erase_if(modules, [&](const Project::Node* module) { return module != main && project.isAddedBySource(*module); });
        auto resources = findResources(project, system);
        std::erase_if(resources, [&](const Project::Node* resource) { return project.isAddedBySource(*resource); });
        std::ranges::copy(resources, std::back_inserter(modules));
    }
    for (const auto* module : modules) {
        arguments.push_back(makePathArgument(module->path, root));
    }
    return {
        .command = CompileCommand::makeProject(std::move(arguments)),
        .directory = toWxString(root),
        .output = toWxString(project.getOutputPath(system)),
        .runDirectory = toWxString(project.getRunDirectory(system)),
        .buildFolder = project.getBuildFolder(),
        .importLibrary = project.getImportLibraryPath(system),
    };
}

auto fbide::findResources(const Project& project, const FbcSystem& system) -> std::vector<const Project::Node*> {
    return system.family == FbcSystem::Family::Windows ? project.getResources() : std::vector<const Project::Node*> {};
}

auto fbide::findNameClash(const std::vector<const Project::Node*>& modules, const Project::Node& main) -> const Project::Node* {
    const auto it = std::ranges::find_if(modules, [&main](const Project::Node* module) {
        return module != &main && module->path.stem() == main.path.stem();
    });
    return it != modules.end() ? *it : nullptr;
}

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------

BuildTask::BuildTask(Context& ctx, ProjectBase& project, Document* source)
: m_ctx(ctx)
, m_project(&project)
, m_projectId(project.getId())
, m_document(source)
, m_config(project.getCompilerConfig(source))
, m_ownReport(ctx, project, source)
, m_report(&m_ownReport) {}

BuildTask::~BuildTask() {
    if (m_process != nullptr) {
        m_process->detach();
    }
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

void BuildTask::compile(const CompileJob& job) {
    prepare(job.output, job.runDirectory, false);
    startCompiler(job);
}

void BuildTask::compileAndRun(const CompileJob& job, const bool quickRun) {
    m_isQuickRun = quickRun;
    prepare(job.output, job.runDirectory, true);
    startCompiler(job);
}

void BuildTask::prepare(const wxString& output, const wxString& runDirectory, const bool run) {
    m_compiledFile = output;
    m_runDirectory = runDirectory;
    m_shouldRun = run;
    auto* project = getProject();
    if (project == nullptr || output.empty() || m_isQuickRun) {
        return; // a quick run makes another program than the one for Run
    }
    if (!project->isEphemeral()) {
        m_inputs = static_cast<const Project*>(project)->getBuildInputs();
    }
    // Else Run after a failed build would start an older program without a word.
    project->setArtefact(getDocument(), {});
}

void BuildTask::finishBuild() {
    // Record the output with the project it was built for, so that `CompilerManager::run`
    // can find it. The user may have switched to another document while the compiler ran, or
    // to another target: then this isn't what Run should start.
    auto* project = getProject();
    if (project == nullptr) {
        clearStatus(); // closed since: nothing more runs
        return;
    }
    if (!m_isQuickRun && (project->isEphemeral() || static_cast<const Project*>(project)->getBuildInputs() == m_inputs)) {
        project->setArtefact(getDocument(), toFsPath(m_compiledFile));
    }
    if (!m_shouldRun) {
        return;
    }

    // A successful compile does not guarantee a runnable executable: a library
    // build (e.g. #cmdline "-dll") produces no exe at the expected path. Alert
    // instead of trying to run a file that was never created.
    if (!wxFileExists(m_compiledFile)) {
        m_ctx.getUIManager().getCompilerLog().add(m_ctx.tr("messages.noExecutable"), CompilerLog::Style::Error);
        clearStatus();
        cleanupTempFiles();
        wxMessageBox(m_ctx.tr("messages.noExecutable"), m_ctx.tr("common.message"), wxICON_EXCLAMATION);
        return;
    }

    run(m_compiledFile, m_runDirectory, m_isQuickRun);
}

void BuildTask::setRunArguments(wxString arguments, const std::vector<BuildCommands::Variable>& variables) {
    m_runArguments = std::move(arguments);
    m_runEnvironment = makeEnvironment(variables);
}

void BuildTask::run(const wxString& executablePath, const wxString& directory, const bool quickRun) {
    if (getProject() == nullptr) {
        // ProjectBase torn down between compile and run — bail without
        // launching a process so we don't fire off a malformed command.
        return;
    }

    m_compiledFile = executablePath;
    m_isQuickRun = quickRun;

    if (!wxDirExists(directory)) {
        clearStatus();
        wxMessageBox(wxString::Format(m_ctx.tr("messages.noRunDirectory"), directory), m_ctx.tr("common.message"), wxICON_EXCLAMATION);
        return;
    }

    const auto cmdStr = buildRunCommand(executablePath);
    auto& log = m_ctx.getUIManager().getCompilerLog();
    log.add(m_ctx.tr("commands.run.name") + ": " + wxFileName(executablePath).GetFullName(), CompilerLog::Style::Title);
    log.add(cmdStr, CompilerLog::Style::Detail);
    m_started = std::chrono::steady_clock::now();

    m_running = true;
    m_ctx.getUIManager().setCompilerState(UIState::Running);
    auto runningStatus = m_ctx.tr("status.running");
    runningStatus.Replace("{file}", wxFileName(executablePath).GetFullName());
    m_ctx.getUIManager().getMainFrame()->SetStatusText(runningStatus);
    const auto onEnd = [this](const ProcessResult& result) {
        m_process = nullptr;
        m_ctx.getUIManager().setCompilerState(UIState::None);
        m_running = false;
        onRunFinished(result);
    };
    m_process = AsyncProcess::exec(cmdStr, directory, false, onEnd, m_runEnvironment);
}

// ---------------------------------------------------------------------------
// Compile pipeline
// ---------------------------------------------------------------------------

void BuildTask::startCompiler(const CompileJob& job) {
    m_job = job;
    m_report->start(job.file);

    // Build command. The resolved config is captured at task construction
    // so a mid-build catalog change (e.g. user editing settings) cannot
    // half-apply across compile and run steps. Validation (reachable fbc
    // + non-empty template) is done up front in CompilerManager via
    // ensureCompilable before this task is created.
    const auto cmdStr = job.command.build(m_config, m_ctx.getConfigManager());

    m_report->logDetail(cmdStr);

    m_running = true;
    m_compiling = true;
    m_ctx.getUIManager().setCompilerState(UIState::Compiling);
    m_report->showProgress(m_ctx.tr("status.compiling"));

    // The log has the version of the compiler. It is known already, or soon.
    m_ctx.getCompilerManager().askSystem(m_config, [] {});
    m_process = AsyncProcess::exec(cmdStr, job.directory, true, [&](const ProcessResult& result) {
        m_process = nullptr;
        onCompileFinished(result);
    });
}

void BuildTask::onCompileFinished(const ProcessResult& result) {
    const auto directory = toFsPath(m_job.directory);
    m_ctx.getUIManager().getCompilerLog().addOutput(result.output, directory);
    m_report->addMessages(readMessages(result.output, directory), getProject() != nullptr);

    if (m_stopped && (!result || !m_job.commands.after.empty())) {
        onFailed(m_report->summary(m_ctx.tr("project.build.stopped")), CompilerLog::Style::Warning);
        return;
    }
    if (!result) {
        onFailed(m_report->summary(m_ctx.tr(m_document == nullptr ? "project.build.failed" : "panels.log.failureMessage")));
        return;
    }

    if (m_job.output.empty()) {
        endBuild();
        showOutcome(m_report->summary(m_ctx.tr("project.build.checked")), CompilerLog::Style::Success);
        return;
    }

    // Record the output before the command too, for Clean to know it when that fails.
    if (!m_job.commands.after.empty() && recordOutput(m_job)) {
        m_command = std::make_unique<CommandRunner>(m_ctx, *m_report, CommandRunner::When::After, [this](const wxString& failure) {
            m_command.reset();
            if (failure.empty()) {
                onBuilt();
            } else {
                std::ignore = recordOutput(m_job); // the command may have changed it
                onFailed(failure);
            }
        });
        m_command->start(m_job.commands);
        return;
    }
    onBuilt();
}

void BuildTask::endBuild() {
    m_ctx.getUIManager().setCompilerState(UIState::None);
    m_running = false;
    m_compiling = false;
}

void BuildTask::onFailed(const wxString& outcome, const CompilerLog::Style style) {
    endBuild();
    showOutcome(outcome, style);
    cleanupTempFiles();
    if (m_onEnd) {
        m_onEnd(false);
    }
}

void BuildTask::onBuilt() {
    const bool isMade = m_job.buildFolder.empty() || recordOutput(m_job);
    if (!isMade && !m_isLast) { // the next project needs it
        auto text = m_ctx.tr("project.build.noResult");
        text.Replace("{file}", m_job.output);
        text.Replace("{code}", "0");
        m_report->addMessages({ { .severity = FbcSeverity::Error, .text = text } });
        onFailed(m_report->summary(m_ctx.tr("project.build.failed")));
        return;
    }
    m_report->addOutput();
    if (!m_isLast) {
        m_running = false;
        m_compiling = false;
        m_onEnd(true);
        return;
    }
    if (!isMade) {
        m_compiledFile.clear(); // what has its name is not from this build
    }
    endBuild();
    showOutcome(
        m_report->summary(m_ctx.tr(m_document == nullptr ? "project.build.done" : "panels.log.successMessage")),
        CompilerLog::Style::Success, toFsPath(m_compiledFile)
    );
    if (m_onEnd) {
        m_onEnd(true);
    }
    finishBuild();
}

void BuildTask::onRunFinished(const ProcessResult& result) {
    // The program has exited — clear the "Running..." status.
    clearStatus();

    auto& log = m_ctx.getUIManager().getCompilerLog();
    if (!result.launched) {
        log.add(m_ctx.tr("panels.log.executionFailed"), CompilerLog::Style::Error);
    } else {
        auto exitLine = m_ctx.tr("panels.log.exitCodeLine");
        exitLine.Replace("{code}", wxString::Format("%d", result.exitCode));
        log.add(exitLine + " (" + describeTime(m_started) + ")");
    }

    if (!result.launched) {
        auto execError = m_ctx.tr("messages.execError");
        execError.Replace("{file}", wxFileName(m_compiledFile).GetFullName());
        wxMessageBox(execError, m_ctx.tr("common.error"), wxICON_ERROR);
    } else if (m_ctx.getConfigManager().config().get_or("commands.showExitCode", false)) {
        wxString msg;
        msg << result.exitCode;
        wxMessageBox(msg, m_ctx.tr("messages.exitCode"));
    }

    cleanupTempFiles();

    auto* frame = m_ctx.getUIManager().getMainFrame();
    frame->Raise();
    frame->SetFocus();

    // ProjectBase should probably have "active" document set, which could be focused,
    // but we shouldn't try to manually guess here.
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

auto BuildTask::buildRunCommand(const wxString& executablePath) const -> wxString {
    // The resolved config (captured at construction) carries the run
    // template + terminal; the parameters are what the user wants now.
    const auto* project = getProject();
    const auto parameters = project != nullptr ? project->getParameters() : wxString {};
    return RunCommand::makeDefault(executablePath).build(m_config, m_runArguments.value_or(parameters));
}

void BuildTask::cleanupTempFiles() {
    if (not m_isQuickRun || not wxDirExists(m_job.directory)) {
        return;
    }

    wxFileName file { TEMPNAME };
    file.ClearExt();
    const auto base = m_job.directory + wxFileName::GetPathSeparator() + file.GetFullName();
    constexpr std::array exts {
        ".BAS",
        ".exe",
        "",
        ".asm",
        ".o",
        ".c",
        ".ll",
    };
    for (const auto& ext : exts) {
        const auto path = base + ext;
        if (wxFileExists(path)) {
            wxRemoveFile(path);
        }
    }
    m_job.directory.clear();
}

auto BuildTask::getProject() const -> ProjectBase* {
    return m_ctx.getWorkspaceManager().contains(m_project) && m_project->getId() == m_projectId ? m_project : nullptr;
}

auto BuildTask::getDocument() const -> Document* {
    return m_ctx.getDocumentManager().contains(m_document) ? m_document : nullptr;
}

void BuildTask::kill() {
    if (m_process != nullptr) {
        m_stopped = true;
        m_process->kill();
    } else if (m_command != nullptr) {
        m_command->stop();
    }
}

void BuildTask::showOutcome(const wxString& outcome, const CompilerLog::Style style, const std::filesystem::path& output) const {
    m_report->logEnd(outcome, style, m_config, output);
    m_ctx.getUIManager().getMainFrame()->SetStatusText(m_document == nullptr ? outcome : wxString {});
}

void BuildTask::clearStatus() const {
    m_ctx.getUIManager().getMainFrame()->SetStatusText(wxEmptyString);
}

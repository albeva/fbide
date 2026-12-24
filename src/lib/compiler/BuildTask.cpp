//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "BuildTask.hpp"
#include <cmake/config.hpp>
#include "CompilerManager.hpp"
#include "FbcOutput.hpp"
#include "RunCommand.hpp"
#include "app/Context.hpp"
#include "config/ConfigManager.hpp"
#include "document/Document.hpp"
#include "document/DocumentManager.hpp"
#include "document/DocumentPath.hpp"
#include "editor/Editor.hpp"
#include "ui/CompilerLog.hpp"
#include "ui/OutputConsole.hpp"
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

auto fbide::makePathArgument(const std::filesystem::path& path, const std::filesystem::path& root) -> wxString {
    const auto relative = path.lexically_relative(root);
    return toWxString(relative.empty() ? path : relative); // empty: on another drive
}

auto fbide::makeOutputArguments(const Project& project, const BuildTarget& target) -> std::vector<wxString> {
    std::vector<wxString> arguments;
    switch (project.getBuildSettings().type) {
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
    arguments.push_back(makePathArgument(project.getOutputPath(target), project.getRoot()->path));
    std::ranges::move(makeArguments(project.getBuildLayer(target), target.platform), std::back_inserter(arguments));
    return arguments;
}

auto CompileJob::forProject(
    const Project& project, std::vector<const Project::Node*> modules, const Project::Node* main, const BuildTarget& target
) -> CompileJob {
    if (const auto it = std::ranges::find(modules, main); it != modules.end()) {
        std::rotate(modules.begin(), it, std::next(it));
    }

    const auto& root = project.getRoot()->path;
    auto arguments = makeOutputArguments(project, target);
    for (const auto* module : modules) {
        arguments.push_back(makePathArgument(module->path, root));
    }
    return {
        .command = CompileCommand::makeProject(std::move(arguments)),
        .directory = toWxString(root),
        .output = toWxString(project.getOutputPath(target)),
        .runDirectory = toWxString(project.getRunDirectory(target)),
    };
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

auto BuildTask::compilerLog() const -> CompilerLog& {
    return m_ctx.getUIManager().getCompilerLog();
}

BuildTask::BuildTask(Context& ctx, ProjectBase& project, Document* source)
: m_ctx(ctx)
, m_project(&project)
, m_projectId(project.getId())
, m_document(source)
, m_config(project.getCompilerConfig(source)) {}

BuildTask::~BuildTask() {
    if (m_process != nullptr) {
        m_process->detach();
    }
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

void BuildTask::compile(const CompileJob& job) {
    m_shouldRun = false;
    m_isQuickRun = false;
    startCompiler(job);
}

void BuildTask::compileAndRun(const CompileJob& job, const bool quickRun) {
    m_shouldRun = true;
    m_isQuickRun = quickRun;
    startCompiler(job);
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

    // A standalone run (not chained from a compile) starts a fresh log.
    if (!m_shouldRun) {
        compilerLog().clear();
    }
    compilerLog().add(CompilerLogSection::RunCommand, cmdStr);

    m_running = true;
    m_ctx.getUIManager().setCompilerState(UIState::Running);
    auto runningStatus = m_ctx.tr("status.running");
    runningStatus.Replace("{file}", wxFileName(executablePath).GetFullName());
    m_ctx.getUIManager().getMainFrame()->SetStatusText(runningStatus);
    m_process = AsyncProcess::exec(cmdStr, directory, false, [&](const ProcessResult& result) {
        m_process = nullptr;
        m_ctx.getUIManager().setCompilerState(UIState::None);
        m_running = false;
        onRunFinished(result);
    });
}

// ---------------------------------------------------------------------------
// Compile pipeline
// ---------------------------------------------------------------------------

void BuildTask::startCompiler(const CompileJob& job) {
    auto* project = getProject();
    if (project == nullptr) {
        return;
    }

    m_buildDir = job.directory;
    m_compiledFile = job.output;
    m_runDirectory = job.runDirectory;
    if (!project->isEphemeral()) {
        m_inputs = static_cast<const Project*>(project)->getBuildInputs();
    }

    // Prepare UI
    auto& ui = m_ctx.getUIManager();
    ui.getOutputConsole().clear();

    // Build command. The resolved config is captured at task construction
    // so a mid-build catalog change (e.g. user editing settings) cannot
    // half-apply across compile and run steps. Validation (reachable fbc
    // + non-empty template) is done up front in CompilerManager via
    // ensureCompilable before this task is created.
    const auto cmdStr = job.command.build(m_config, m_ctx.getConfigManager());

    compilerLog().clear();
    compilerLog().add(CompilerLogSection::CompilerCommand, cmdStr);

    // Arm the running state *before* the synchronous probe below. The probe
    // pumps a nested event loop, so a Compile/Run command dispatched inside it
    // would otherwise see isRunning() == false, pass CompilerManager's re-entry
    // guard, and replace m_task — freeing the BuildTask whose startCompiler is
    // still on the stack. Setting it here makes that re-entry a no-op.
    m_running = true;
    m_ctx.getUIManager().setCompilerState(UIState::Compiling);
    setStatus("status.compiling");

    // Probe the active config's compiler version *before* launching the async
    // compile. probeCompilerVersion runs a synchronous wxExecute (with its own
    // nested event loop); calling it from onCompileFinished would re-enter wx's
    // child-process machinery inside the compile process's OnTerminate handler
    // and deadlock. appendSystemInfo() reads the cached value instead.
    m_fbcVersion = m_ctx.getCompilerManager().probeCompilerVersion(m_config.path);
    m_process = AsyncProcess::exec(cmdStr, m_buildDir, true, [&](const ProcessResult& result) {
        m_process = nullptr;
        m_ctx.getUIManager().setCompilerState(UIState::None);
        m_running = false;
        onCompileFinished(result);
    });
}

void BuildTask::onCompileFinished(const ProcessResult& result) {
    // Capture the compiler output verbatim and route it to the console.
    if (!result.output.empty()) {
        wxString outputText;
        for (const auto& line : result.output) {
            if (line.empty()) {
                continue;
            }
            if (!outputText.empty()) {
                outputText << "\n";
            }
            outputText << line;
        }
        compilerLog().add(CompilerLogSection::CompilerOutput, outputText);
        showErrors(result.output);
    }

    if (!result) {
        compilerLog().add(CompilerLogSection::CompileResult, m_ctx.tr("dialogs.log.failureMessage"));
        appendSystemInfo();
        clearStatus();
        cleanupTempFiles();
        return;
    }

    auto generatedLine = m_ctx.tr("dialogs.log.generatedExecutable");
    generatedLine.Replace("{path}", m_compiledFile);
    compilerLog().add(
        CompilerLogSection::CompileResult,
        m_ctx.tr("dialogs.log.successMessage") + "\n" + generatedLine
    );

    appendSystemInfo();

    // Record the produced executable with the project it was built for, so
    // subsequent run() invocations (without a fresh compile) can find it. The
    // user may have switched to another document while the compiler ran, or to
    // another profile: then this isn't what Run should start. Neither is what was
    // built before, as this may have overwritten it.
    auto* project = getProject();
    if (project != nullptr) {
        const bool isCurrent = project->isEphemeral() || static_cast<const Project*>(project)->getBuildInputs() == m_inputs;
        project->setArtefact(getDocument(), isCurrent ? toFsPath(m_compiledFile) : std::filesystem::path {});
    }

    if (!m_shouldRun || project == nullptr) {
        clearStatus(); // compile-only, or closed since: nothing more runs
        return;
    }

    // A successful compile does not guarantee a runnable executable: a library
    // build (e.g. #cmdline "-dll") produces no exe at the expected path. Alert
    // instead of trying to run a file that was never created.
    if (!wxFileExists(m_compiledFile)) {
        compilerLog().add(CompilerLogSection::RunResult, m_ctx.tr("messages.noExecutable"));
        clearStatus();
        cleanupTempFiles();
        wxMessageBox(m_ctx.tr("messages.noExecutable"), m_ctx.tr("common.message"), wxICON_EXCLAMATION);
        return;
    }

    run(m_compiledFile, m_runDirectory, m_isQuickRun);
}

void BuildTask::onRunFinished(const ProcessResult& result) {
    // The program has exited — clear the "Running..." status.
    clearStatus();

    if (!result.launched) {
        compilerLog().add(CompilerLogSection::RunResult, m_ctx.tr("dialogs.log.executionFailed"));
    } else {
        auto exitLine = m_ctx.tr("dialogs.log.exitCodeLine");
        exitLine.Replace("{code}", wxString::Format("%d", result.exitCode));
        compilerLog().add(CompilerLogSection::RunResult, exitLine);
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
// Compiler output
// ---------------------------------------------------------------------------

void BuildTask::showErrors(const wxArrayString& output) {
    auto& console = m_ctx.getUIManager().getOutputConsole();

    // show console first, then populate it, otherwise glitches happen
    m_ctx.getUIManager().showConsole(true);
    const auto thaw = FreezeLock(&console);

    const auto directory = toFsPath(m_buildDir);
    bool navigated = getProject() == nullptr; // closed since: leave its files closed

    for (const auto& line : output) {
        if (line.empty()) {
            continue;
        }

        auto message = parseFbcLine(line, directory);
        const bool hasFile = !message.file.empty() && wxFileExists(toWxString(message.file));
        if (!hasFile) {
            // Show the whole line, with nothing to click on.
            message = { .severity = message.severity, .text = line };
            message.text.Replace("\t", "  ");
        }
        console.addItem(message);

        if (!navigated && hasFile && message.severity == FbcSeverity::Error && message.line != -1) {
            m_ctx.getCompilerManager().goToError(message.line, toWxString(message.file));
            navigated = true;
        }
    }
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

auto BuildTask::buildRunCommand(const wxString& executablePath) const -> wxString {
    // The resolved config (captured at construction) carries the run
    // template + terminal; the parameters are what the user wants now.
    const auto* project = getProject();
    return RunCommand::makeDefault(executablePath).build(m_config, project != nullptr ? project->getParameters() : wxString {});
}

void BuildTask::appendSystemInfo() {
    wxString info = m_ctx.tr("dialogs.log.fbidePrefix") + wxString(cmake::project.version);
    if (!m_fbcVersion.empty()) {
        info << "\n" << m_ctx.tr("dialogs.log.fbcPrefix") + m_fbcVersion;
    }
    info << "\n" << m_ctx.tr("dialogs.log.osPrefix") + wxGetOsDescription();
    compilerLog().add(CompilerLogSection::SystemInfo, info);
}

void BuildTask::cleanupTempFiles() {
    if (not m_isQuickRun || not wxDirExists(m_buildDir)) {
        return;
    }

    wxFileName file { TEMPNAME };
    file.ClearExt();
    const auto base = m_buildDir + wxFileName::GetPathSeparator() + file.GetFullName();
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
    m_buildDir.clear();
}

auto BuildTask::getProject() const -> ProjectBase* {
    return m_ctx.getWorkspaceManager().contains(m_project) && m_project->getId() == m_projectId ? m_project : nullptr;
}

auto BuildTask::getDocument() const -> Document* {
    return m_ctx.getDocumentManager().contains(m_document) ? m_document : nullptr;
}

void BuildTask::kill() {
    if (m_process != nullptr) {
        m_process->kill();
    }
}

void BuildTask::setStatus(const wxString& path) const {
    m_ctx.getUIManager().getMainFrame()->SetStatusText(m_ctx.tr(path));
}

void BuildTask::clearStatus() const {
    m_ctx.getUIManager().getMainFrame()->SetStatusText(wxEmptyString);
}

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "AsyncProcess.hpp"
#include "BuildReport.hpp"
#include "CompileCommand.hpp"
#include "CompilerConfigCatalog.hpp"
#include "workspace/Project.hpp"

namespace fbide {
class Context;
class CompilerLog;
class Document;
enum class CompilerLogSection : std::size_t;

/// One call of fbc.
struct CompileJob final {
    CompileCommand command;
    wxString directory;       ///< Folder to run fbc in. Its messages are relative to it.
    wxString output {};       ///< The file that it makes. Empty when it only looks for errors.
    wxString runDirectory {}; ///< Folder to run the output in.
    /// Of a project: where to note that this has made the output, see `recordOutput`.
    std::filesystem::path buildFolder {};
    std::filesystem::path importLibrary {}; ///< See `Project::getImportLibraryPath`.
    std::int64_t started = 0;               ///< See `startOneCall`. An older output isn't from this.

    /// Compile the standalone file `source` to an executable next to it.
    [[nodiscard]] static auto forFile(const wxString& source) -> CompileJob;

    /// Compile `modules` and link them to the output of `project` for `target`. The
    /// `main` module goes first, which is what makes it the main one. May be null.
    [[nodiscard]] static auto forProject(
        const Project& project, std::vector<const Project::Node*> modules, const Project::Node* main, const BuildTarget& target
    ) -> CompileJob;
};

/// `path` as an argument for fbc running in `root`: relative, unless it is on another drive.
[[nodiscard]] auto makePathArgument(const std::filesystem::path& path, const std::filesystem::path& root) -> wxString;

/// The arguments for making the output of `project` for `target`, but not the files to
/// make it from: sources, or objects.
[[nodiscard]] auto makeOutputArguments(const Project& project, const BuildTarget& target) -> std::vector<wxString>;

/// The one of `modules` that has the same name as `main`, or null. In one call fbc
/// looks at the name without folder and extension, and would take both for the main
/// module. Upper and lower case differ for it, on Windows too.
[[nodiscard]] auto findNameClash(const std::vector<const Project::Node*>& modules, const Project::Node& main) -> const Project::Node*;

/// Handles the compile-and-run lifecycle for a single project.
///
/// All compilation and execution is asynchronous via AsyncProcess.
/// Created by CompilerManager for each compile/run operation. Compiles with one
/// call of fbc. When a project is built in steps, `BuildRunner` does that between
/// `prepare` and `finishBuild`.
class BuildTask final {
public:
    NO_COPY_AND_MOVE(BuildTask)

    /// Canonical filename for the QuickRun temp source.
    static constexpr auto TEMPNAME = "FBIDETEMP.BAS";

    /// Create a build process for the standalone file `source`, or for all of
    /// `project` when that is null. The raw pointers are stored, but every
    /// post-construction access goes through `getProject` / `getDocument`, which
    /// validate liveness (a safe pointer-set scan, never dereferenced) so a
    /// teardown mid-flight returns null instead of landing on a freed instance.
    BuildTask(Context& ctx, ProjectBase& project, Document* source);

    /// Sever any in-flight process's callback before teardown — the callback
    /// captures `this`, so a late OnTerminate after destruction would be a
    /// use-after-free. Does not kill the child (shutdown does that explicitly
    /// via `CompilerManager::killProcess`).
    ~BuildTask();

    /// Remember what is going to be built, and in which folder to `run` it after that. There is
    /// nothing to run for the user until `finishBuild`.
    void prepare(const wxString& output, const wxString& runDirectory, bool run);

    /// The output was made: have the user's next Run start it, and run it now if that is wanted.
    void finishBuild();

    /// Keep `lock` until the compiler has ended.
    void hold(std::unique_ptr<wxSingleInstanceChecker> lock) { m_lock = std::move(lock); }

    /// Do `job` asynchronously.
    void compile(const CompileJob& job);

    /// Do `job` and run the resulting executable.
    void compileAndRun(const CompileJob& job, bool quickRun);

    /// Run a previously compiled executable in the folder `directory`.
    void run(const wxString& executablePath, const wxString& directory, bool quickRun);

    /// Whether an async process is currently running.
    [[nodiscard]] auto isRunning() const -> bool { return m_running; }

    /// Whether that is the compiler, not the program of the user.
    [[nodiscard]] auto isCompiling() const -> bool { return m_compiling; }

    /// Is this a quickrun task?
    [[nodiscard]] auto isQuickRun() const -> bool { return m_isQuickRun; }

    /// Resolve the bound project, or `nullptr` if it has been torn down
    /// since this task was constructed. Liveness checked via
    /// `WorkspaceManager::contains` and the id, as a project that is opened
    /// later may get the same address. So callers can use the returned
    /// pointer without a separate validity check.
    [[nodiscard]] auto getProject() const -> ProjectBase*;

    /// The document this task was started for — not necessarily the active one
    /// any more — or `nullptr` if it has been closed since, and when a project
    /// is built.
    [[nodiscard]] auto getDocument() const -> Document*;

    /// Kill this task
    void kill();

private:
    /// Start the compiler asynchronously.
    void startCompiler(const CompileJob& job);

    /// Handle compiler process completion.
    void onCompileFinished(const ProcessResult& result);

    /// Handle run process completion.
    void onRunFinished(const ProcessResult& result);

    /// Build the run command from config template and executable path.
    [[nodiscard]] auto buildRunCommand(const wxString& executablePath) const -> wxString;

    /// The compiler-log window — owns the section content and rendering.
    [[nodiscard]] auto compilerLog() const -> CompilerLog&;

    /// Clean up temp files from quick run.
    void cleanupTempFiles();

    /// Set status bar text from a locale path.
    void setStatus(const wxString& path) const;

    /// Show how the build of a project ended, `path` in the locale, with what it reported.
    void showOutcome(const wxString& path) const;

    /// Clear the status bar text (compile / run finished).
    void clearStatus() const;

    Context& m_ctx;                    ///< Application context.
    ProjectBase* m_project;            ///< ProjectBase this task is bound to (validated via WorkspaceManager).
    ProjectBase::Id m_projectId;       ///< Tells `m_project` from a later one at the same address.
    Document* m_document;              ///< Document being built (validated via DocumentManager); null for a project.
    ResolvedCompilerConfig m_config;   ///< Snapshot captured at construction — stable across compile + run.
    BuildReport m_report;              ///< Output list and log.
    CompileJob m_job;                  ///< What is compiled.
    bool m_running = false;            ///< True while a process is in flight.
    bool m_compiling = false;          ///< True while that is the compiler.
    bool m_stopped = false;            ///< True when the user ended it.
    bool m_shouldRun = false;          ///< True when a successful compile should chain into run.
    bool m_isQuickRun = false;         ///< True for QuickRun (compile to temp file + run).
    wxString m_compiledFile;           ///< Path of the file that is compiled or run.
    wxString m_runDirectory;           ///< Folder to run the compiled file in.
    Project::BuildInputs m_inputs;     ///< What a project is built with, to notice when that changes meanwhile.
    AsyncProcess* m_process = nullptr; ///< In-flight async process (self-deleting).
    /// Keeps other FBIdes from building the project.
    std::unique_ptr<wxSingleInstanceChecker> m_lock;
};

} // namespace fbide

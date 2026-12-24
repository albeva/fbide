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
#include "CommandRunner.hpp"
#include "CompileCommand.hpp"
#include "CompilerConfigCatalog.hpp"
#include "workspace/Project.hpp"

namespace fbide {
class BuildView;
class Context;
class Document;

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
    BuildCommands commands {};              ///< The one after the build runs when the output was made.
    wxString file {};                       ///< For the log, when it only looks for errors: the source.

    /// Compile the standalone file `source` to an executable next to it.
    [[nodiscard]] static auto forFile(const wxString& source) -> CompileJob;

    /// Compile `modules`, and the resource scripts, and link them to the output of `project` for
    /// `system`. The `main` module goes first, which is what makes it the main one. May be null, unless fbc
    /// gets only that one. `options` are further ones for fbc.
    [[nodiscard]] static auto forProject(
        const Project& project, std::vector<const Project::Node*> modules, const Project::Node* main, const FbcSystem& system,
        const std::vector<wxString>& options = {}
    ) -> CompileJob;
};

/// The arguments for making the output of `project` for `system`, but not the files to
/// make it from: sources, or objects. Has the libraries of the projects that it uses.
[[nodiscard]] auto makeOutputArguments(const Project& project, const FbcSystem& system) -> std::vector<wxString>;

/// Create the `folder` for an output, and copy the dynamic libraries of the projects that it uses there, except
/// those that are there with the same content. Returns what failed, the folder or a library, or an empty path.
[[nodiscard]] auto prepareOutputFolder(const std::filesystem::path& folder, const std::vector<std::filesystem::path>& libraries) -> std::filesystem::path;

/// A file that a build makes, besides those in the build folder.
struct WrittenFile final {
    const Project* project; ///< The one that makes it, also when another one copies it.
    std::filesystem::path path;
};

/// Those of a build of all `projects`: outputs, import libraries, and copies of dynamic libraries.
[[nodiscard]] auto findWrittenFiles(const std::vector<const Project*>& projects, const FbcSystem& system) -> std::vector<WrittenFile>;

/// Two of `files` that are the same one, but from different projects.
[[nodiscard]] auto findClash(const std::vector<WrittenFile>& files) -> std::optional<std::pair<WrittenFile, WrittenFile>>;

/// The resource scripts to compile for `system`. Only Windows has a use for them.
[[nodiscard]] auto findResources(const Project& project, const FbcSystem& system) -> std::vector<const Project::Node*>;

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

    /// For a project: use `report` until the build has ended, and call `onEnd` then. Unless this
    /// `isLast`, another project is built when it succeeds, so the user isn't told of the end.
    void take(BuildReport& report, const bool isLast, std::function<void(bool success)> onEnd) {
        m_report = &report;
        m_isLast = isLast;
        m_onEnd = std::move(onEnd);
    }

    /// Do `job` asynchronously.
    void compile(const CompileJob& job);

    /// Do `job` and run the resulting executable.
    void compileAndRun(const CompileJob& job, bool quickRun);

    /// Have `run` start the program with these `arguments` instead of those of the project, and with `variables`
    /// in its environment. For make, which runs the program of the project then.
    void setRunArguments(wxString arguments, const std::vector<BuildCommands::Variable>& variables);

    /// Run a previously compiled executable in the folder `directory`.
    void run(const wxString& executablePath, const wxString& directory, bool quickRun);

    /// Whether an async process is currently running.
    [[nodiscard]] auto isRunning() const -> bool { return m_running; }

    /// Whether that builds something, and is not the program of the user.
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

    /// The compiler has succeeded, and so has the command after the build, if there is one.
    void onBuilt();

    /// The build has failed: show `outcome`, see `showOutcome`.
    void onFailed(const wxString& outcome, CompilerLog::Style style = CompilerLog::Style::Error);

    /// The build of what this has compiled has ended, whatever the result.
    void endBuild();

    /// Handle run process completion.
    void onRunFinished(const ProcessResult& result);

    /// Build the run command from config template and executable path.
    [[nodiscard]] auto buildRunCommand(const wxString& executablePath) const -> wxString;

    /// Clean up temp files from quick run.
    void cleanupTempFiles();

    /// Show in the log how the build ended, and for a project in the status bar as well. `output` is what it has made.
    void showOutcome(const wxString& outcome, CompilerLog::Style style, const std::filesystem::path& output = {}) const;

    /// Clear the status bar text (compile / run finished).
    void clearStatus() const;

    [[nodiscard]] auto view() const -> BuildView&;

    Context& m_ctx;                                     ///< Application context.
    ProjectBase* m_project;                             ///< ProjectBase this task is bound to (validated via WorkspaceManager).
    ProjectBase::Id m_projectId;                        ///< Tells `m_project` from a later one at the same address.
    Document* m_document;                               ///< Document being built (validated via DocumentManager); null for a project.
    ResolvedCompilerConfig m_config;                    ///< Snapshot captured at construction — stable across compile + run.
    BuildReport m_ownReport;                            ///< Output list and log.
    BuildReport* m_report;                              ///< That one, or the one from `take`.
    bool m_isLast = true;                               ///< See `take`.
    std::function<void(bool)> m_onEnd;                  ///< See `take`.
    CompileJob m_job;                                   ///< What is compiled.
    bool m_running = false;                             ///< True while a process is in flight.
    bool m_compiling = false;                           ///< True while that is the compiler, or the command after the build.
    bool m_stopped = false;                             ///< True when the user ended it.
    bool m_shouldRun = false;                           ///< True when a successful compile should chain into run.
    bool m_isQuickRun = false;                          ///< True for QuickRun (compile to temp file + run).
    wxString m_compiledFile;                            ///< Path of the file that is compiled or run.
    wxString m_runDirectory;                            ///< Folder to run the compiled file in.
    std::optional<wxString> m_runArguments;             ///< See `setRunArguments`.
    wxEnvVariableHashMap m_runEnvironment;              ///< The same. Empty for that of FBIde.
    std::chrono::steady_clock::time_point m_started {}; ///< When the program was.
    Project::BuildInputs m_inputs;                      ///< What a project is built with, to notice when that changes meanwhile.
    AsyncProcess* m_process = nullptr;                  ///< In-flight async process (self-deleting).
    std::unique_ptr<CommandRunner> m_command;           ///< The command after the build, while it runs.
};

} // namespace fbide

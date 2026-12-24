//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "CommandRunner.hpp"
#include "ui/CompilerLog.hpp"
#include "workspace/Project.hpp"

namespace fbide {
class BackgroundWorker;
struct BuildCommands;
class BuildReport;
struct BuildRequest;
class BuildRunner;
class BuildTask;
class BuildView;
class CompilerConfigCatalog;
struct CompileJob;
struct ResolvedCompilerConfig;
class SourceQuery;
class Document;
class Context;
class AsyncProcess;
struct FbcSystemInfo;
#ifdef __WXMSW__
class FbcAsyncDetect;
#endif

/**
 * Owns FBIde's relationship with `fbc`: the compile / run / quickrun
 * commands, the compiler probe, and the single in-flight `BuildTask`. For a
 * project that is built in steps there is a `BuildRunner` as well. The build of the open project is a
 * `ProjectBuild`, from its first step to the last one. It has the projects that this one uses, which are
 * built before it, one after the other.
 *
 * **Owns:** the current `m_task` and `m_runner`, and the worker.
 * **Owned by:** `Context`.
 * **Threading:** use it on the UI thread. `AsyncProcess` starts compilers from there, as wxWidgets
 * can't do it elsewhere, and calls back there when they end. What reads or writes the files of a
 * project takes long on a slow disk, so a `BackgroundWorker` does that: planning a build, checking its
 * steps, copying libraries, and cleaning.
 * **What is built:** the active standalone file, or the open project when
 * one of its files or no file at all is active.
 * **Single in-flight:** while a task is running, the active-project
 * guard reports none, so a new build can't start and `m_task` is only
 * ever replaced when idle. Two builds cannot race. Shutdown kills an
 * in-flight build explicitly (`UIManager::onClose` → `shutDown`);
 * `~BuildTask` then severs the async callback so a late `OnTerminate`
 * can't touch the freed task.
 *
 * **Output:** all that a build or run shows goes to a `BuildView`, which is the window unless a command like
 * `fbide build` sets another one. That one can't ask the user anything, so what would do so fails there.
 *
 * See @ref compiler.
 */
class CompilerManager final {
public:
    NO_COPY_AND_MOVE(CompilerManager)

    /// Construct without probing the compiler.
    explicit CompilerManager(Context& ctx);
    /// Out-of-line so the destructor sees the full `BuildTask` definition.
    ~CompilerManager();

    /// Compile the active document or project.
    void compile();

    /// Compile and run the active document or project.
    void compileAndRun();

    /// Delete what earlier builds of the project have made, then compile it.
    void rebuild();

    /// Delete what earlier builds of the project have made, for the target that
    /// is chosen. With a makefile that is up to make.
    void clean() { clean(false); }

    /// Look for errors in the active source file of the project: compile it with
    /// the settings of the project, without linking.
    void compileFile();

    /// The active document as a file that `compileFile` can compile, or null.
    [[nodiscard]] auto getActiveSource() const -> const Project::Node*;

    /// Run the previously compiled executable (or offer to compile first).
    void run();

    /// Compile active document as temp file, run, then clean up.
    void quickRun();

    /// Where builds and runs show what they do.
    [[nodiscard]] auto getView() const -> BuildView& { return *m_view; }
    /// Use `view` instead of the window. Only before the first build.
    void setView(std::unique_ptr<BuildView> view);

    /// Whether something is built or run, or about to be.
    [[nodiscard]] auto isBusy() const -> bool;

    /// Whether the last build or clean of a project got to its end.
    [[nodiscard]] auto hasSucceeded() const -> bool { return m_succeeded; }

    /// Kill active compile or run task
    void killProcess();

    /// `project` is about to be closed: end the compilers that build it. A program
    /// that runs goes on.
    void stopBuild(const Project& project);

    /// FBIde is about to close: end whatever runs, and don't hear of it any more.
    void shutDown();

    /// Ask fbc again what `#cmdline` in the main file of `project`, which is open, says about its output. Calls
    /// `onChange` when that has changed. Does nothing during a build, as that asks itself.
    void refreshSourceOptions(const Project& project, std::function<void()> onChange);

    /// The field for the make to use on the compiler page of the settings of FBIde, for its `focusPath`.
    static constexpr auto kMakeField = "make";

    /// Where the settings of FBIde have how many compilers may run at once. 0 is
    /// for as many as the processor has threads.
    static constexpr auto kProcessesKey = "build.processes";
    [[nodiscard]] static auto defaultProcessCount() -> unsigned;

    /// Navigate to an error by line number and file name.
    void goToError(int line, const wxString& fileName) const;

    /// What the compiler of `cfg` makes programs for: the system, and the symbols
    /// it defines for that. And its version. Null until `askSystem` has the answer. This is kept
    /// per compiler and the `-target` and `-arch` in the template of `cfg`.
    [[nodiscard]] auto findSystem(const ResolvedCompilerConfig& cfg) const -> const FbcSystemInfo*;

    /// The system of `cfg`, or the one FBIde runs on while that isn't known.
    [[nodiscard]] auto getSystem(const ResolvedCompilerConfig& cfg) const -> FbcSystem;

    /// Have the compiler of `cfg` read the stub resources/ide/fbc-defines.bas to
    /// learn its system, without waiting for it. `onDone` is called from the event
    /// loop, also when the compiler gave no useful answer. Returns false, and never
    /// calls it, when the system is known or there is no compiler to ask.
    auto askSystem(const ResolvedCompilerConfig& cfg, std::function<void()> onDone) -> bool;

    /// Resolve `compiler.path` against the IDE's appDir and verify the
    /// binary exists/is executable. Returns the resolved absolute path,
    /// or empty when the path is unset or missing.
    [[nodiscard]] auto resolveCompilerBinary() const -> wxString;

    /// Startup probe: when the configured compiler binary is missing,
    /// surface a wxRichMessageDialog with a "Don't show again" checkbox.
    /// "Yes" opens the Settings dialog focused on the Compiler tab; the
    /// checkbox toggles `alerts.ignore.missingCompilerBinary` so future
    /// launches stay silent. No-op when the binary is reachable or the
    /// ignore flag is set. Call once after the main frame is created.
    void checkCompilerOnStartup() const;

    /// First-launch only: asynchronously auto-detect fbc (next to fbide.exe, as
    /// a bundled installer ships it, or on PATH) and install the resulting
    /// `[compiler]` configuration, persisting it like the Settings-dialog
    /// auto-detect would, and refreshing the toolbar/status-bar configuration
    /// display. Probes `fbc --version` via `AsyncProcess` so startup never
    /// spins a nested event loop (issue #127). `onDone(true)` when a compiler
    /// was found and configured, `onDone(false)` otherwise — the caller falls
    /// back to `checkCompilerOnStartup()`. Windows-only; elsewhere `onDone(false)`
    /// immediately.
    void detectCompilerOnFirstRunAsync(std::function<void(bool)> onDone);

    /// After auto-detecting fbc, wire up the bundled FreeBASIC manual: look
    /// for `FB-manual-<version>.chm` next to the detected compiler and store it as
    /// `paths.helpFile`. Only fills an empty help path — never overwrites a
    /// user-set one. Called by both the first-run and Settings-dialog
    /// auto-detect paths. Windows-only; a no-op elsewhere.
    void linkBundledHelpFile() const;

    /// Show the "compiler not found" prompt without the silence checkbox
    /// (used by the build flow when the user explicitly invokes compile/
    /// run): the alert is always relevant because the user just asked for
    /// the compiler. "Yes" opens the Settings dialog on the Compiler tab.
    void promptMissingCompiler() const;

    /// Catalog of available compiler configurations (canonical Default
    /// plus any user-defined `[compiler/*]` sections).
    [[nodiscard]] auto catalog() -> CompilerConfigCatalog& { return *m_catalog; }
    [[nodiscard]] auto catalog() const -> const CompilerConfigCatalog& { return *m_catalog; }

    /// Create the toolbar combobox with the compiler configurations, or with
    /// the targets of a project, and sync it to the active document. Called by `UIManager::configureToolBar` when it
    /// sees the reserved `CommandId::Configuration` entry — but only in
    /// the toolbar-hosted mode (when configurations aren't routed to the
    /// status bar). Toolbar takes ownership. Runs again each time the toolbar is rebuilt.
    [[nodiscard]] auto createConfigurationCombo(wxAuiToolBar* parent) -> wxComboBox*;

    /// The same for the one with the projects that can be built, for an open project that uses others.
    [[nodiscard]] auto createProjectCombo(wxAuiToolBar* parent) -> wxComboBox*;

    /// Remove both comboboxes from their toolbar and destroy them, as far as they exist.
    void destroyCombos();

    /// Bring everything that depends on the compiler configuration and the
    /// target up to date. Call after a settings dialog OK that mutated the
    /// catalog, and after a change to the targets or options of a project.
    void refreshConfigurationCombo();

    /// Notify the manager that the active document changed (or there
    /// is no active document — pass `nullptr`). Updates the combobox
    /// selection and enabled state.
    void onActiveDocumentChanged(Document* doc);

    /// The name of the compiler configuration of the active document, or of the
    /// target of the project (empty for a standalone file other than a FreeBASIC
    /// source — the status-bar selector hides in that case).
    [[nodiscard]] auto configurationStatusLabel() const -> wxString;

    /// Build a popup menu with what the combobox has, as radio items (current
    /// one checked). Used by the status-bar selector.
    [[nodiscard]] auto buildConfigurationMenu() const -> std::unique_ptr<wxMenu>;

    /// Apply a status-bar menu selection — same normalisation as the
    /// toolbar combobox path.
    void applyConfigurationMenuSelection(int menuId) const;

    /// First menu-item ID reserved for the status-bar configuration
    /// popup. The index of the entry is added to the base — used by
    /// `buildConfigurationMenu` / `applyConfigurationMenuSelection`.
    static constexpr int kStatusMenuIdBase = wxID_HIGHEST + 10500;

private:
    /// Get the active project if it supports `action`, or nullptr if not
    /// (no active project, or a build is already in-flight).
    [[nodiscard]] auto getActiveProject(ProjectBase::Capability action) const -> ProjectBase*;

    /// The files of a project that are compiled.
    struct ProjectSources final {
        std::vector<const Project::Node*> modules;
        const Project::Node* main = nullptr; ///< One of them; null for a static library.
        bool isOneCall = false;              ///< Whether to compile them with a single call of fbc.
    };

    /// Compile what is active. `action` is Compile, CompileAndRun or Rebuild. `isAsked` when fbc has just
    /// told the options in the source, see `waitForSourceOptions`.
    void build(ProjectBase::Capability action, bool isAsked = false);
    void buildProject(Project& project, ProjectBase::Capability action, bool isAsked);
    void clean(bool isAsked);

    /// A build of a project and the ones that it uses.
    struct ProjectBuild;

    /// Build the current project of `m_build`, beginning with the command before its build.
    void buildNext();

    /// The rest, after that command.
    void continueBuild();

    /// Create the folder for the output of `project` in the background, with the dynamic libraries that it needs.
    /// Calls `then` when `m_build` can go on after that.
    void prepareOutput(const Project& project, const FbcSystem& system, std::function<void()> then);

    /// Start the compiler for the current project of `m_build`.
    void buildInOneCall(CompileJob job);
    void buildInSteps(BuildRequest request);

    /// The same with make. `onMade` when that has succeeded.
    void buildWithMake();
    void onMade();

    /// Have make run the program of `project`, which is active.
    void runWithMake(Project& project);

    /// Run a command of the current project of `m_build`, and call `then` when it has succeeded and `m_build` can go on.
    void runCommand(CommandRunner::When when, std::function<void()> then);

    /// The project that `m_build` is for. Null when it was closed.
    [[nodiscard]] auto findBuilt() const -> Project*;

    /// Whether `m_build` can go on: the user hasn't stopped it, closed the project, or changed how it is built.
    /// Else ends it. Ask after everything that takes a while, as the project may be gone.
    [[nodiscard]] auto canGoOn() -> bool;

    /// The compilers of the current project of `m_build` have ended. Goes on with the next one.
    void onProjectBuilt(bool success);

    /// Give up `m_build`, with `status` in the status bar and, unless it is empty, in the log.
    void endBuild(const wxString& status, CompilerLog::Style style = CompilerLog::Style::Normal);

    /// Whether the system can run `commands` of `project`. Tells the user when it can't.
    [[nodiscard]] auto checkCommands(const Project& project, const BuildCommands& commands) const -> bool;

    /// Delete in the background what builds of `project` have made. Then builds the projects of `m_build`, or
    /// ends it when that has none. `make` is for a project with a makefile.
    void startClean(Project& project, const FbcSystem& system, const std::filesystem::path& make);
    void cleanWithMake(const Project& project, const BuildCommands& commands);

    /// The locks for a build of `projects`, see `lockBuildFolder`. Empty after telling
    /// the user that another FBIde has one.
    [[nodiscard]] auto lockBuild(const std::vector<const Project*>& projects) const -> std::vector<std::unique_ptr<wxSingleInstanceChecker>>;

    /// How many compilers may run at once.
    [[nodiscard]] auto getProcessCount() const -> std::size_t;

    /// Whether the system that `project` is built for is known. When not, ask for it, show that a
    /// build is starting, and call `then` once it is known. That doesn't happen
    /// when the user stops the build or goes to something else meanwhile.
    [[nodiscard]] auto waitForSystem(const Project& project, std::function<void()> then) -> bool;

    /// Leave the state that `waitForSystem` shows. False when it isn't waiting.
    auto endWaiting() -> bool;

    /// Whether `#cmdline` in the main file of `project` counts, so fbc has to be asked before a build.
    [[nodiscard]] static auto hasSourceOptions(const Project* project) -> bool;

    /// Whether the compiler of `cfg` knows `#cmdline`. Also when its version isn't known.
    [[nodiscard]] auto hasCmdline(const ResolvedCompilerConfig& cfg) const -> bool;

    /// Ask for the options in the sources of `projects`, for a build of `project`. Shows and does the same as
    /// `waitForSystem` meanwhile, but calls `then` always, and maybe at once.
    void waitForSourceOptions(const Project& project, std::vector<const Project*> projects, std::function<void()> then);

    /// The same without showing anything. Each of `projects` is `project`, or one of its dependencies.
    void askSourceOptions(const Project& project, std::vector<const Project*> projects, std::function<void()> then);

    /// The make to use, when one of `projects` has a makefile. Else an empty path. Null after telling the user
    /// that there is none.
    [[nodiscard]] auto ensureMake(const std::vector<const Project*>& projects) const -> std::optional<std::filesystem::path>;

    /// Find what to compile. Returns nullopt when the user was told why `project` can't be built.
    /// With `mayBeOneCall`, a project with only one module is built in one call.
    [[nodiscard]] auto findSources(const Project& project, bool mayBeOneCall) const -> std::optional<ProjectSources>;

    /// Whether each of `projects` that makes a program has a main file. Asks for that of `built`, which
    /// uses the others, when there is no telling. For the others the answer could not be stored.
    [[nodiscard]] auto ensureMainFiles(Project& built, const std::vector<const Project*>& projects) const -> bool;

    /// Whether the settings of `project` have no flag that breaks a build. Tells
    /// the user about one.
    [[nodiscard]] auto checkFlags(const Project& project) const -> bool;

    /// Whether `unreadable`, from `CompileCommand::findUnreadable`, is empty. Tells
    /// the user about the name in it.
    [[nodiscard]] auto isReadable(const Project& project, const wxString& unreadable) const -> bool;

    /// Let the user choose the main file of `project` from its `modules`, and
    /// store the answer. False when cancelled.
    [[nodiscard]] auto askMainFile(Project& project, const std::vector<const Project::Node*>& modules) const -> bool;

    /// Whether `project`, which had this `id`, is still open, or used by the open one. While a message
    /// box is shown another FBIde can have a file opened here that replaces it.
    [[nodiscard]] auto isOpen(const Project& project, ProjectBase::Id id) const -> bool;

    /// Tell the user why a project can't be built. Names it when it isn't the one that the user chose.
    void showBuildProblem(const Project& project, const wxString& message) const;
    void showBuildProblem(const wxString& message) const;

    /// Ensure the standalone file `doc` is saved. Returns false if that was
    /// cancelled or skipped.
    [[nodiscard]] auto ensureSaved(Document& doc) const -> bool;

    /// The same for all open files that have a name, for a build of `project`, with one question that
    /// the user can turn off.
    [[nodiscard]] auto ensureSaved(const Project& project) const -> bool;

    /// The project whose state the dropdown reflects: the one to build, or without
    /// an open project that of the active document. `nullptr` for a standalone
    /// file that isn't FreeBASIC. Read live so the
    /// dropdown always tracks the current build target.
    [[nodiscard]] auto configurationProject() const -> ProjectBase*;

    /// An entry of the dropdown in the toolbar, and of the menu of the status bar.
    struct Choice final {
        wxString label;
        std::variant<wxString, BuildTarget::Id> value; ///< Slug of a compiler configuration, or a target.
        bool selected;
    };

    /// What the user can choose for the next build: the targets of a project, or
    /// the compiler configurations for a standalone file.
    [[nodiscard]] auto getChoices() const -> std::vector<Choice>;

    /// The user picked the entry at `index` of `getChoices`.
    void choose(std::size_t index) const;

    /// Mirror the resolved configuration label into the status-bar
    /// field, when the configuration status-bar layout is active.
    void pushStatusBarLabel() const;

    /// Validate that `cfg` can compile: a reachable fbc binary and a
    /// non-empty compile-command template. On the first missing piece
    /// alert the user and (on confirm) open Settings at that field;
    /// returns false so the caller aborts the build.
    [[nodiscard]] auto ensureCompilable(const ResolvedCompilerConfig& cfg) const -> bool;

    /// Validate that `cfg` can run a built executable: a non-empty
    /// run-command template. Same alert-and-open-settings behaviour.
    [[nodiscard]] auto ensureRunnable(const ResolvedCompilerConfig& cfg) const -> bool;

    /// Yes/No "configure now?" alert with its own title + message. On
    /// Yes, open Settings at `target` (a `focusPath` deep-link).
    void promptConfigure(const wxString& titleKey, const wxString& messageKey, const wxString& target) const;

    Context& m_ctx;                                   ///< Application context.
    std::unique_ptr<CompilerConfigCatalog> m_catalog; ///< Resolved view of `[compiler]` + `[compiler/*]`.
    std::unique_ptr<BuildView> m_view;                ///< Never null.
    std::unique_ptr<ProjectBuild> m_build;            ///< While a project is built. The next two use its report.
    std::unique_ptr<BuildTask> m_task;                ///< In-flight task (`nullptr` when idle).
    std::unique_ptr<BuildRunner> m_runner;            ///< Compiles for `m_task` when a project is built in steps.
    std::optional<ProjectBase::Id> m_waitingToBuild;  ///< Project of `waitForSystem`, while it waits.
    bool m_succeeded = false;                         ///< See `hasSucceeded`.
    std::shared_ptr<SourceQuery> m_sourceQuery;       ///< The last one, which may have its answer.
#ifdef __WXMSW__
    std::unique_ptr<FbcAsyncDetect> m_detect;         ///< In-flight first-run async fbc detection (detached on teardown).
#endif
    wxComboBox* m_configCombo = nullptr;              ///< Toolbar-owned widget. Null when the toolbar has none,
    wxComboBox* m_projectCombo = nullptr;             ///< as with this one.
    Document* m_lastActiveDoc = nullptr;              ///< Last document the combobox was synced to.

    /// The command that has the compiler of `cfg` tell its system, without the file
    /// to write. Also the key of the answer.
    [[nodiscard]] auto systemCommand(const ResolvedCompilerConfig& cfg) const -> wxString;

    /// A `systemCommand` that runs.
    struct SystemQuery final {
        AsyncProcess* process = nullptr; ///< Detached on teardown.
        std::vector<std::function<void()>> waiting;
    };
    std::unordered_map<wxString, SystemQuery> m_systemQueries; ///< By `systemCommand`.
    std::unordered_map<wxString, FbcSystemInfo> m_systems;     ///< The answers so far.

    /// For all that takes long. Null once FBIde closes. The last member, as what it does may use the others.
    std::unique_ptr<BackgroundWorker> m_worker;
};

} // namespace fbide

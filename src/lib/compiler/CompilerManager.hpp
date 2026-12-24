//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "workspace/Project.hpp"

namespace fbide {
class BuildRunner;
class BuildTask;
class CompilerConfigCatalog;
struct ResolvedCompilerConfig;
class Document;
class Context;
class AsyncProcess;
struct FbcTargetInfo;
#ifdef __WXMSW__
class FbcAsyncDetect;
#endif

/**
 * Owns FBIde's relationship with `fbc`: the compile / run / quickrun
 * commands, the compiler probe, and the single in-flight `BuildTask`. For a
 * project that is built in steps there is a `BuildRunner` as well.
 *
 * **Owns:** the current `m_task` and `m_runner`.
 * **Owned by:** `Context`.
 * **Threading:** UI thread only. `BuildTask` spawns `AsyncProcess`,
 * which is async with a UI-thread callback — there is no
 * compiler-side worker.
 * **What is built:** the active standalone file, or the open project when
 * one of its files or no file at all is active.
 * **Single in-flight:** while a task is running, the active-project
 * guard reports none, so a new build can't start and `m_task` is only
 * ever replaced when idle. Two builds cannot race. Shutdown kills an
 * in-flight build explicitly (`UIManager::onClose` → `shutDown`);
 * `~BuildTask` then severs the async callback so a late `OnTerminate`
 * can't touch the freed task.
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

    /// Delete what earlier builds of the project have made, for the compiler
    /// configuration and the profile that are chosen.
    void clean();

    /// Look for errors in the active source file of the project: compile it with
    /// the settings of the project, without linking.
    void compileFile();

    /// The active document as a file that `compileFile` can compile, or null.
    [[nodiscard]] auto getActiveSource() const -> const Project::Node*;

    /// Run the previously compiled executable (or offer to compile first).
    void run();

    /// Compile active document as temp file, run, then clean up.
    void quickRun();

    /// Kill active compile or run task
    void killProcess();

    /// `project` is about to be closed: end the compilers that build it. A program
    /// that runs goes on.
    void stopBuild(const Project& project);

    /// FBIde is about to close: end whatever runs, and don't hear of it any more.
    void shutDown();

    /// Where the settings of FBIde have how many compilers may run at once. 0 is
    /// for as many as the processor has threads.
    static constexpr auto kProcessesKey = "build.processes";
    [[nodiscard]] static auto defaultProcessCount() -> unsigned;

    /// Show compiler log dialog with full output.
    void showCompilerLog() const;

    /// Navigate to an error by line number and file name.
    void goToError(int line, const wxString& fileName) const;

    /// What the compiler of `cfg` makes programs for: the target, and the symbols
    /// it defines for that. And its version. Null until `askTarget` has the answer. This is kept
    /// per compiler and the `-target` and `-arch` in the template of `cfg`.
    [[nodiscard]] auto findTarget(const ResolvedCompilerConfig& cfg) const -> const FbcTargetInfo*;

    /// The target of `cfg`, or the system FBIde runs on while that isn't known.
    [[nodiscard]] auto getTarget(const ResolvedCompilerConfig& cfg) const -> BuildTarget;

    /// Have the compiler of `cfg` read the stub resources/ide/fbc-defines.bas to
    /// learn its target, without waiting for it. `onDone` is called from the event
    /// loop, also when the compiler gave no useful answer. Returns false, and never
    /// calls it, when the target is known or there is no compiler to ask.
    auto askTarget(const ResolvedCompilerConfig& cfg, std::function<void()> onDone) -> bool;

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

    /// Create the toolbar configuration combobox and sync it to the
    /// active document. Called by `UIManager::configureToolBar` when it
    /// sees the reserved `CommandId::Configuration` entry — but only in
    /// the toolbar-hosted mode (when configurations aren't routed to the
    /// status bar). Toolbar takes ownership. May run again on a runtime
    /// preference toggle that rebuilds the toolbar.
    [[nodiscard]] auto createConfigurationCombo(wxAuiToolBar* parent) -> wxComboBox*;

    /// Create the dropdown with the profiles of the open project, which stands
    /// next to the configuration. Works like `createConfigurationCombo`.
    [[nodiscard]] auto createProfileCombo(wxAuiToolBar* parent) -> wxComboBox*;

    /// Remove the comboboxes from their toolbar and destroy the widgets.
    /// No-op when they don't exist. Paired with
    /// `createConfigurationCombo` so only one of the two configuration
    /// surfaces (toolbar combobox / status-bar selector) is ever
    /// allocated.
    void destroyConfigurationCombos();

    /// True when the toolbar combobox currently exists.
    [[nodiscard]] auto hasConfigurationCombo() const -> bool { return m_configCombo != nullptr; }
    /// The same for the one with the profiles.
    [[nodiscard]] auto hasProfileCombo() const -> bool { return m_profileCombo != nullptr; }

    /// Bring everything that depends on the compiler configuration and the
    /// profile up to date. Call after a settings dialog OK that mutated the
    /// catalog, and after `Project::setOptions`.
    void refreshConfigurationCombo();

    /// Notify the manager that the active document changed (or there
    /// is no active document — pass `nullptr`). Updates the combobox
    /// selection and enabled state.
    void onActiveDocumentChanged(Document* doc);

    /// Resolve the display label for the configuration of the active
    /// document or project, with the profile of a project (empty when that
    /// is a standalone file other than a FreeBASIC source — the status-bar
    /// selector hides in that case).
    [[nodiscard]] auto configurationStatusLabel() const -> wxString;

    /// Build a popup menu listing every catalog entry as a radio item
    /// (current one checked), and the profiles when a project is built.
    /// Used by the status-bar selector.
    [[nodiscard]] auto buildConfigurationMenu() const -> std::unique_ptr<wxMenu>;

    /// Apply a status-bar menu selection — same normalisation as the
    /// toolbar combobox path.
    void applyConfigurationMenuSelection(int menuId) const;

    /// First menu-item ID reserved for the status-bar configuration
    /// popup. Each catalog entry's index is added to the base — used
    /// by `buildConfigurationMenu` / `applyConfigurationMenuSelection`
    /// and by `UIManager::onStatusBarClick`.
    static constexpr int kStatusMenuIdBase = wxID_HIGHEST + 10500;
    /// The same for the profiles, by the value of `BuildProfile`.
    static constexpr int kProfileMenuIdBase = kStatusMenuIdBase - 10;

private:
    /// Get the active project if it supports `action`, or nullptr if not
    /// (no active project, or a build is already in-flight).
    [[nodiscard]] auto getActiveProject(ProjectBase::Capability action) const -> ProjectBase*;

    /// The files of a project that are compiled.
    struct ProjectSources final {
        std::vector<const Project::Node*> modules;
        const Project::Node* main = nullptr; ///< One of them; null for a static library.
    };

    /// Compile what is active. `action` is Compile, CompileAndRun or Rebuild.
    void build(ProjectBase::Capability action);
    void buildProject(Project& project, ProjectBase::Capability action);

    /// Whether `project` is built with a single call of fbc.
    [[nodiscard]] static auto isOneCall(const Project& project, const ProjectSources& sources) -> bool;

    /// Delete what builds of `project` have made, and say so. The caller has the
    /// lock. False when a file could not be deleted.
    auto clean(Project& project, const BuildTarget& target) const -> bool;

    /// The lock for a build of `project`, see `lockBuildFolder`. Null after telling
    /// the user that another FBIde has it.
    [[nodiscard]] auto lockBuild(const Project& project) const -> std::unique_ptr<wxSingleInstanceChecker>;

    /// How many compilers may run at once.
    [[nodiscard]] auto getProcessCount() const -> std::size_t;

    /// Whether the target of `project` is known. When not, ask for it, show that a
    /// build is starting, and call `then` once it is known. That doesn't happen
    /// when the user stops the build or goes to something else meanwhile.
    [[nodiscard]] auto waitForTarget(const Project& project, std::function<void()> then) -> bool;

    /// Leave the state that `waitForTarget` shows. False when it isn't waiting.
    auto endWaiting() -> bool;

    /// Do what has to happen before `project` is built: check it, save its files,
    /// create the folder for the output. Asks for the main file when there is no
    /// telling. Returns nullopt when the user cancelled, or was told why it can't
    /// be built.
    [[nodiscard]] auto prepareProject(Project& project) const -> std::optional<ProjectSources>;

    /// Whether the settings of `project` have no flag that breaks a build. Tells
    /// the user about one.
    [[nodiscard]] auto checkFlags(const Project& project) const -> bool;

    /// Whether `unreadable`, from `CompileCommand::findUnreadable`, is empty. Tells
    /// the user about the name in it.
    [[nodiscard]] auto isReadable(const wxString& unreadable) const -> bool;

    /// Let the user choose the main file of `project` from its `modules`, and
    /// store the answer. Null when cancelled.
    [[nodiscard]] auto askMainFile(Project& project, const std::vector<const Project::Node*>& modules) const -> const Project::Node*;

    /// Whether `project`, which had this `id`, is still the open one. While a message
    /// box is shown another FBIde can have a file opened here that replaces it.
    [[nodiscard]] auto isOpen(const Project& project, ProjectBase::Id id) const -> bool;

    /// Tell the user why `project` can't be built.
    void showBuildProblem(const wxString& message) const;

    /// Ensure the standalone file `doc` is saved. Returns false if that was
    /// cancelled or skipped.
    [[nodiscard]] auto ensureSaved(Document& doc) const -> bool;

    /// The same for all open files of `project`, with one question that the
    /// user can turn off.
    [[nodiscard]] auto ensureSaved(const Project& project) const -> bool;

    /// The project whose compiler configuration the dropdown reflects: that
    /// of the active document, or the open one without a document. `nullptr`
    /// for a standalone file that isn't FreeBASIC. Read live from the active
    /// document so the dropdown always tracks the current build target.
    [[nodiscard]] auto configurationProject() const -> ProjectBase*;

    /// Slug of the configuration that builds the active document or
    /// `project`, which is `configurationProject()`.
    [[nodiscard]] auto currentSlug(const ProjectBase& project) const -> wxString;

    /// Apply the "matches active → empty" normalisation and store the
    /// resulting selection with the active document or project. The
    /// configuration dropdown handlers are the only callers.
    void setConfiguration(const wxString& pickedSlug) const;

    /// `configurationProject()` when that is a project with a profile, else null.
    [[nodiscard]] auto profileProject() const -> Project*;

    /// Choose how `profileProject()` is built.
    void setProfile(BuildProfile profile) const;
    /// Name of `profile` in the language of the user.
    [[nodiscard]] auto profileName(BuildProfile profile) const -> wxString;

    /// Rebuild the combobox display names from the current catalog
    /// state. Item order mirrors `catalog().all()`, so a selection index
    /// maps straight back through `catalog().at()`.
    void populateConfigurationCombo() const;

    /// React to the user picking an entry in the toolbar combobox.
    void onConfigurationComboSelected() const;

    /// Look up a combobox item index by slug — uses the per-item
    /// `wxStringClientData` set during populate so the lookup is
    /// independent of the catalog order (the combo only holds
    /// visible-or-pinned entries, not every catalog entry).
    [[nodiscard]] auto comboIndexForSlug(const wxString& slug) const -> int;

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
    std::unique_ptr<BuildTask> m_task;                ///< In-flight task (`nullptr` when idle).
    std::unique_ptr<BuildRunner> m_runner;            ///< Compiles for `m_task` when a project is built in steps.
    std::optional<ProjectBase::Id> m_waitingToBuild;  ///< Project of `waitForTarget`, while it waits.
#ifdef __WXMSW__
    std::unique_ptr<FbcAsyncDetect> m_detect;         ///< In-flight first-run async fbc detection (detached on teardown).
#endif
    wxComboBox* m_configCombo = nullptr;              ///< Toolbar-owned widget; non-null after configureToolBar.
    wxComboBox* m_profileCombo = nullptr;             ///< The same; only while a project is open.
    Document* m_lastActiveDoc = nullptr;              ///< Last document the combobox was synced to.

    /// The command that has the compiler of `cfg` tell its target, without the file
    /// to write. Also the key of the answer.
    [[nodiscard]] auto targetCommand(const ResolvedCompilerConfig& cfg) const -> wxString;

    /// A `targetCommand` that runs.
    struct TargetQuery final {
        AsyncProcess* process = nullptr; ///< Detached on teardown.
        std::vector<std::function<void()>> waiting;
    };
    std::unordered_map<wxString, TargetQuery> m_targetQueries; ///< By `targetCommand`.
    std::unordered_map<wxString, FbcTargetInfo> m_targets;     ///< The answers so far.
};

} // namespace fbide

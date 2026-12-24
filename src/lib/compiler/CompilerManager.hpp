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
class BuildTask;
struct CompileJob;
class CompilerConfigCatalog;
struct ResolvedCompilerConfig;
class Document;
class Context;
class AsyncProcess;
#ifdef __WXMSW__
class FbcAsyncDetect;
#endif

/**
 * Owns FBIde's relationship with `fbc`: the compile / run / quickrun
 * commands, the compiler probe, the runtime parameters, and the
 * single in-flight `BuildTask`.
 *
 * **Owns:** the current `m_task` (`unique_ptr<BuildTask>`) and the
 * runtime `m_parameters`.
 * **Owned by:** `Context`.
 * **Threading:** UI thread only. `BuildTask` spawns `AsyncProcess`,
 * which is async with a UI-thread callback — there is no
 * compiler-side worker.
 * **What is built:** the active standalone file, or the open project when
 * one of its files or no file at all is active.
 * **Single in-flight:** while a task is running, the active-project
 * guard reports none, so a new build can't start and `m_task` is only
 * ever replaced when idle. Two builds cannot race. Shutdown kills an
 * in-flight build explicitly (`UIManager::onClose` → `killProcess`);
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

    /// Run the previously compiled executable (or offer to compile first).
    void run();

    /// Compile active document as temp file, run, then clean up.
    void quickRun();

    /// Kill active compile or run task
    void killProcess() const;

    /// Show compiler log dialog with full output.
    void showCompilerLog() const;

    /// Navigate to an error by line number and file name.
    void goToError(int line, const wxString& fileName) const;

    /// Run `<compiler> --version` for the given compiler path (resolved
    /// against the IDE appDir) and return the first output line. Empty
    /// when the path is unset, not executable, or produced no output.
    /// Not cached — each build probes the compiler of its own resolved
    /// configuration, so the log reflects the active configuration.
    [[nodiscard]] auto probeCompilerVersion(const std::filesystem::path& compilerPath) const -> wxString;

    /// Compile the fbc-defines probe stub (resources/ide/fbc-defines.bas) with
    /// the given compiler and return its predefined OS/architecture symbols
    /// (lowercased). Cached per resolved compiler path, so the stub is built at
    /// most once per compiler. Empty when the compiler or stub is unreachable.
    /// Feeds the intellisense preprocessor evaluator alongside -d defines.
    [[nodiscard]] auto builtinDefines(const std::filesystem::path& compilerPath) const
        -> const std::unordered_set<std::string>&;

    /// Asynchronously probe and cache the active configuration's built-in
    /// defines up front (at startup) so intellisense's first parse doesn't pay
    /// the one-off compiler-probe latency. Runs `fbc -c <stub>` via
    /// `AsyncProcess` (no blocking / nested event loop — issue #127). `onDone`
    /// fires exactly once on the UI thread; immediately when already cached or
    /// fbc is unreachable.
    void warmBuiltinDefinesAsync(std::function<void()> onDone);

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
    /// for `FB-manual-<version>.chm` next to the detected compiler (the
    /// version comes from `probeCompilerVersion`) and store it as
    /// `paths.helpFile`. Only fills an empty help path — never overwrites a
    /// user-set one. Called by both the first-run and Settings-dialog
    /// auto-detect paths. Windows-only; a no-op elsewhere.
    void linkBundledHelpFile() const;

    /// Show the "compiler not found" prompt without the silence checkbox
    /// (used by the build flow when the user explicitly invokes compile/
    /// run): the alert is always relevant because the user just asked for
    /// the compiler. "Yes" opens the Settings dialog on the Compiler tab.
    void promptMissingCompiler() const;

    /// Get runtime parameters for the executable.
    [[nodiscard]] auto getParameters() const -> const wxString& { return m_parameters; }

    /// Set runtime parameters (from the parameters dialog).
    void setParameters(const wxString& params) { m_parameters = params; }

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

    /// Remove the combobox from its toolbar and destroy the widget.
    /// No-op when the combobox doesn't exist. Paired with
    /// `createConfigurationCombo` so only one of the two configuration
    /// surfaces (toolbar combobox / status-bar selector) is ever
    /// allocated.
    void destroyConfigurationCombo();

    /// True when the toolbar combobox currently exists.
    [[nodiscard]] auto hasConfigurationCombo() const -> bool { return m_configCombo != nullptr; }

    /// Re-populate the combobox from the catalog. Call after a settings
    /// dialog OK that mutated the catalog.
    void refreshConfigurationCombo();

    /// Notify the manager that the active document changed (or there
    /// is no active document — pass `nullptr`). Updates the combobox
    /// selection and enabled state.
    void onActiveDocumentChanged(Document* doc);

    /// Resolve the display label for the configuration of the active
    /// document or project (empty when that is a standalone file other
    /// than a FreeBASIC source — the status-bar selector hides in that case).
    [[nodiscard]] auto configurationStatusLabel() const -> wxString;

    /// Build a popup menu listing every catalog entry as a radio item
    /// (current one checked). Used by the status-bar selector.
    [[nodiscard]] auto buildConfigurationMenu() const -> std::unique_ptr<wxMenu>;

    /// Apply a status-bar menu selection — same normalisation as the
    /// toolbar combobox path.
    void applyConfigurationMenuSelection(int menuId) const;

    /// First menu-item ID reserved for the status-bar configuration
    /// popup. Each catalog entry's index is added to the base — used
    /// by `buildConfigurationMenu` / `applyConfigurationMenuSelection`
    /// and by `UIManager::onStatusBarClick`.
    static constexpr int kStatusMenuIdBase = wxID_HIGHEST + 10500;

private:
    /// Get the active project if it supports `action`, or nullptr if not
    /// (no active project, or a build is already in-flight).
    [[nodiscard]] auto getActiveProject(ProjectBase::Capability action) const -> ProjectBase*;

    /// Compile what is active, and run it if wanted.
    void build(bool run);

    /// The job of building `project` with one call of fbc, once its files are
    /// saved. Asks for the main file when there is no telling. Returns nullopt
    /// when the user cancelled, or was told why it can't be built.
    [[nodiscard]] auto prepareProject(Project& project) const -> std::optional<CompileJob>;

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
    AsyncProcess* m_warmProcess = nullptr;            ///< In-flight async builtin-defines probe (detached on teardown).
#ifdef __WXMSW__
    std::unique_ptr<FbcAsyncDetect> m_detect;         ///< In-flight first-run async fbc detection (detached on teardown).
#endif
    wxString m_parameters;                            ///< Runtime parameters set via the Parameters dialog.
    wxComboBox* m_configCombo = nullptr;              ///< Toolbar-owned widget; non-null after configureToolBar.
    Document* m_lastActiveDoc = nullptr;              ///< Last document the combobox was synced to.

    /// Resolved compiler path → its probed built-in defines. Lazily filled by
    /// `builtinDefines`; mutable so that const getter can cache.
    mutable std::unordered_map<std::string, std::unordered_set<std::string>> m_builtinDefinesCache;
};

} // namespace fbide

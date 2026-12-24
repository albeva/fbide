//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "ArtiProvider.hpp"
#include "OutputConsole.hpp"
#include "StatusBarHandler.hpp"
#include "UIState.hpp"
#include "command/CommandId.hpp"

namespace fbide {
class CompilerLog;
class Context;

/// RAII guard around `wxWindow::Freeze` / `Thaw`. Suppresses repaint
/// thrash during bulk UI updates; thaws on scope exit.
class [[nodiscard]] FreezeLock final {
public:
    NO_COPY_AND_MOVE(FreezeLock)

    /// Freeze `window` immediately if non-null. Thaws on destruction.
    explicit FreezeLock(wxWindow* window)
    : m_wnd(window) {
        if (window != nullptr) {
            window->Freeze();
        }
    }

    /// Thaw the held window if non-null.
    ~FreezeLock() {
        if (m_wnd != nullptr) {
            m_wnd->Thaw();
        }
    }

private:
    wxWindow* m_wnd; ///< Window to thaw on scope exit (nullable).
};

/**
 * Builds and owns the main application chrome: frame, menus, toolbar,
 * status bar, AUI dock, document notebook, sidebar notebook, and the
 * output pane. Does not implement any command logic — handlers
 * live on `CommandManager`.
 *
 * **Owns:** every wx control attached to the main frame plus the
 * `ArtiProvider`.
 * **Owned by:** `Context`.
 * **Threading:** UI thread only.
 * **State model:** carries two `UIState` slots — `m_documentState`
 * (set by DocumentManager from tab focus) and `m_compilerState`
 * (set by CompilerManager from build lifecycle). Compiler state
 * takes precedence; `applyState` translates the effective state into
 * `enabled` flags on `mutableIds[]`. See @ref commands.
 *
 * See @ref ui.
 */
class UIManager final : public wxEvtHandler {
public:
    NO_COPY_AND_MOVE(UIManager)

    /// Construct without building any UI; `createMainFrame` does that later.
    explicit UIManager(Context& ctx);
    /// Detach the AUI manager from the frame.
    ~UIManager() override;

    /// Access the application context — for widgets that already hold a
    /// `UIManager*` and need localisation lookups (status bar, editor).
    [[nodiscard]] auto getContext() const -> Context& { return m_ctx; }

    /// Build the main application frame with all UI elements.
    void createMainFrame();

    /// Get the main frame.
    [[nodiscard]] auto getMainFrame() -> wxFrame* { return m_frame; }

    /// Recompute the enable / disable state of non-build mutable
    /// commands based on the active document. Disables everything
    /// when no document is active; disables FB-only edit operations
    /// (Comment / Uncomment / Format / Subs) when the active document
    /// is not FreeBASIC. Also chains into `DocumentManager::syncEditCommands`
    /// for the fine-grained Undo / Redo / Cut / Copy / Paste / SelectAll mask.
    void syncDocCommands();

    /// Recompute the enable / disable state of build commands
    /// (Compile / CompileAndRun / Run / QuickRun / KillProcess) from
    /// the active `ProjectBase`'s capabilities. When the compiler state is
    /// `Compiling` or `Running`, all build commands are frozen and
    /// `KillProcess` is enabled regardless of capabilities.
    void syncBuildCommands();

    /// Enable / disable the project commands (currently `Close Project`) from
    /// whether a persistent project is open. Called by `WorkspaceManager` after
    /// a project is opened or closed.
    void syncProjectCommands();

    /// Set the compiler-level UI state (None, Compiling, Running).
    /// Drives status-bar feedback for long-running jobs and overrides
    /// `syncBuildCommands` to freeze the build set while a process is
    /// in flight.
    void setCompilerState(UIState state);

    /// Force editors to update settings.
    void updateSettings();

    /// Show the messages of the compiler. Leaves the other tab in front when the user has it open.
    void showConsole();

    /// Show the log of the compiler.
    void showCompilerLog();

    /// Bring status bar and toolbar in line with the `commands.configurationInStatusBar`
    /// preference and the open project: adjust the status-bar field count, and rebuild
    /// the toolbar when it should have other controls. Called once at startup, again from
    /// `updateSettings` so changes take effect without a restart, and when a
    /// project was opened, closed or changed.
    void refreshConfigurationDisplay();

    /// Access the status-bar handler — used by `Editor` to push line
    /// / column + per-document fields, and by `CompilerManager` to
    /// refresh the configuration label on catalog changes.
    [[nodiscard]] auto getStatusBar() -> StatusBarHandler& { return m_statusBar; }
    [[nodiscard]] auto getStatusBar() const -> const StatusBarHandler& { return m_statusBar; }

    /// Get the output console.
    [[nodiscard]] auto getOutputConsole() -> OutputConsole& { return *m_console; }

    /// Get the icon/bitmap provider.
    [[nodiscard]] auto getArtProvider() -> ArtiProvider& { return *m_artProvider; }
    /// Const overload of `getArtProvider`.
    [[nodiscard]] auto getArtProvider() const -> const ArtiProvider& { return *m_artProvider; }

    /// Get the log of the compiler.
    [[nodiscard]] auto getCompilerLog() -> CompilerLog&;

    /// Freeze main window, returning object which will thaw when it goes out of scope
    [[nodiscard]] auto freeze() -> FreezeLock;

    /// Rebuild the window title from the current state — the active session and
    /// the active document. Call after either changes.
    void updateTitle();

    /// Wipe every document-scoped status-bar field (line:col, type, EOL,
    /// encoding). The field-index schema lives in `createStatusBar` and
    /// shouldn't leak to callers; `DocumentManager::closeFile` calls
    /// this when the last tab closes.
    void clearDocumentStatus();

private:
    /// Set the enabled flag on a single command. No-op when the
    /// command id has no registered entry.
    void setEnabled(CommandId id, bool enabled) const;

    /// Frame close — defers to `DocumentManager::prepareToQuit`.
    void onClose(wxCloseEvent& event);
    /// Build the main menu bar from `layout.ini` + locale.
    void configureMenuBar();
    /// Recursively populate a single menu by id from layout.
    void configureMenuItems(wxMenu* menu, const wxString& id, bool addSeparators);
    /// What decides which of the entries in `layout.ini` the toolbar has.
    struct ToolbarContent final {
        bool configurations = false; ///< Has the dropdown with compiler configurations or targets.
        bool projects = false;       ///< Has the one with projects.
        bool isProject = false;      ///< Has the commands that need a project, and not those for one file.

        auto operator==(const ToolbarContent&) const -> bool = default;
    };
    /// What the toolbar should have now.
    [[nodiscard]] auto getToolbarContent() const -> ToolbarContent;
    /// Build the toolbar from `layout.ini`. Re-entrant: a second call
    /// rebuilds in place.
    void configureToolBar();
    /// Append the external-links submenu under Help.
    void generateExternalLinks(wxMenu* menu);

    /// Create the multi-field status bar by delegating to
    /// `StatusBarHandler`.
    void createStatusBar();
    /// Create AUI panes, document notebook, sidebar notebook, output pane.
    void createLayout();
    /// Show the output pane.
    void showOutput();
    /// Sync the output-console pane's visibility with the `viewResult` command.
    void syncConsoleState(bool visible) const;
    /// Re-read system colours into every wxAUI art provider (dock,
    /// notebook tabs, toolbar). Called once after the layout is
    /// built; SetAppearance only re-paints native widgets, AUI's
    /// cached palette has to be refreshed explicitly.
    void refreshAuiArt() const;
    /// Capture the current frame size + position into `config["window"]`.
    void saveWindowGeometry();
    /// Serialise the current wxAUI pane layout into `config["aui"]["perspective"]`.
    /// Called on close after every document tab has been disposed of, so the
    /// stored layout reflects only the chrome (toolbars, sidebar, output) and
    /// no transient document state.
    void saveAuiPerspective();
    /// Apply a previously saved perspective string back onto `m_aui`. No-op if
    /// the config key is missing. Must run after every pane has been added so
    /// pane lookup by name succeeds.
    void loadAuiPerspective();
    void resetToolbarSize();

    Context& m_ctx;                               ///< Application context.
    UIState m_compilerState = UIState::None;      ///< Compiler-side state slot (overrides build capabilities).
    wxAuiManager m_aui;                           ///< AUI dock manager for the frame.
    StatusBarHandler m_statusBar;                 ///< Status-bar field layout, content, and click routing.
    std::unique_ptr<ArtiProvider> m_artProvider;  ///< Icon/bitmap dispatch for menus + toolbar.
    Unowned<wxAuiNotebook> m_output;              ///< Output pane, with the next two as its tabs.
    Unowned<OutputConsole> m_console;             ///< Messages of the compiler.
    Unowned<CompilerLog> m_compilerLog;           ///< What was run for a build.
    Unowned<wxFrame> m_frame;                     ///< Top-level frame.
    Unowned<wxAuiToolBar> m_auiToolbar;           ///< AUI-managed toolbar pane.
    ToolbarContent m_toolbarContent;              ///< What it was built with.
    Unowned<wxAuiNotebook> m_sideBar;             ///< Sidebar (Browser/Subs) notebook.
    std::vector<wxMenuItem*> m_externalLinkItems; ///< Live menu items in the dynamic external-links submenu.

    // Document-level commands toggled by `syncDocCommands`. Edit commands
    // here (Undo, Redo, Cut, Copy, Paste, SelectAll) get their broad "is
    // there an editor" gate from syncDocCommands; `CommandManager::syncEditCommands`
    // applies the fine-grained mask (CanUndo, has selection, clipboard,
    // etc.) via `CommandEntry::setForceDisabled`.
    //
    // Build commands (`kBuildCommandIds` and KillProcess) are intentionally NOT here — they are driven by
    // `syncBuildCommands` from the active `ProjectBase`'s capabilities
    // plus `m_compilerState`. FB-only edit operations (Comment /
    // Uncomment / Format / Subs) live in `kFreeBasicEditCommandIds`
    // below and get an extra disable pass when the active document
    // is not FreeBASIC.
    static constexpr std::array mutableIds = {
        CommandId::Save,
        CommandId::SaveAs,
        CommandId::Close,
        CommandId::Undo,
        CommandId::Redo,
        CommandId::Cut,
        CommandId::Copy,
        CommandId::Paste,
        CommandId::SelectAll,
        CommandId::Find,
        CommandId::Replace,
        CommandId::SaveAll,
        CommandId::CloseAll,
        CommandId::SelectLine,
        CommandId::IndentIncrease,
        CommandId::IndentDecrease,
        CommandId::Comment,
        CommandId::Uncomment,
        CommandId::FindNext,
        CommandId::FindPrevious,
        CommandId::GotoLine,
        CommandId::Format,
        CommandId::Reformat,
        // CommandId::Result,
        CommandId::Subs,
    };

    /// FB-only edit operations — disabled when the active document
    /// isn't FreeBASIC. Subset of `mutableIds`.
    static constexpr std::array kFreeBasicEditCommandIds = {
        CommandId::Comment,
        CommandId::Uncomment,
        CommandId::Format,
        CommandId::Reformat,
        CommandId::Subs,
    };

    /// Build / run command set — driven by `syncBuildCommands` rather
    /// than by `mutableIds` membership, so the active project's
    /// capabilities can gate each one independently.
    static constexpr std::array kBuildCommandIds = {
        CommandId::Compile,
        CommandId::CompileAndRun,
        CommandId::Run,
        CommandId::QuickRun,
        CommandId::CompileFile,
        CommandId::Rebuild,
        CommandId::Clean,
    };

    /// What goes along with building, whatever the capabilities and also during
    /// a build — enabled by `syncBuildCommands` while there is an active project.
    static constexpr std::array kBuildToolCommandIds = {
        CommandId::CompilerLog,
        CommandId::CmdPrompt,
        CommandId::Parameters,
        CommandId::ShowExitCode,
    };

    wxDECLARE_EVENT_TABLE();
};

} // namespace fbide

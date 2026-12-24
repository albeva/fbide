//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
// ReSharper disable CppMemberFunctionMayBeConst
// ReSharper disable CppMemberFunctionMayBeStatic
#include "CommandManager.hpp"
#include "about/AboutDialog.hpp"
#include "app/Context.hpp"
#include "compiler/CompilerConfigCatalog.hpp"
#include "compiler/CompilerManager.hpp"
#include "config/ConfigManager.hpp"
#include "config/FileHistory.hpp"
#include "document/Document.hpp"
#include "document/DocumentManager.hpp"
#include "document/DocumentPath.hpp"
#include "editor/Editor.hpp"
#include "editor/EditorSearchService.hpp"
#include "format/FormatDialog.hpp"
#include "format/QuickFormat.hpp"
#include "help/HelpManager.hpp"
#include "settings/SettingsDialog.hpp"
#include "sidebar/SideBarManager.hpp"
#include "ui/CompilerLog.hpp"
#include "ui/UIManager.hpp"
#include "ui/utilities/SystemShell.hpp"
#include "update/UpdateManager.hpp"
#include "workspace/WorkspaceManager.hpp"
using namespace fbide;

// clang-format off
wxBEGIN_EVENT_TABLE(CommandManager, wxEvtHandler)
    EVT_MENU(wxID_ANY, CommandManager::onAnyEvent)
    EVT_AUI_PANE_CLOSE(CommandManager::onAuiPaneClose)
    // File
    EVT_MENU(+CommandId::New,          CommandManager::onNew)
    EVT_MENU(+CommandId::Open,         CommandManager::onOpen)
    EVT_MENU(+CommandId::Save,         CommandManager::onSave)
    EVT_MENU(+CommandId::SaveAs,       CommandManager::onSaveAs)
    EVT_MENU(+CommandId::SaveAll,      CommandManager::onSaveAll)
    EVT_MENU(+CommandId::Close,        CommandManager::onClose)
    EVT_MENU(+CommandId::CloseAll,     CommandManager::onCloseAll)
    EVT_MENU(+CommandId::NewProject,   CommandManager::onNewProject)
    EVT_MENU(+CommandId::CloseProject, CommandManager::onCloseProject)
    EVT_MENU(+CommandId::NewWindow,    CommandManager::onNewWindow)
    EVT_MENU(+CommandId::Quit,         CommandManager::onQuit)
    EVT_MENU(+CommandId::SessionNew,    CommandManager::onSessionNew)
    EVT_MENU(+CommandId::SessionSaveAs, CommandManager::onSessionSaveAs)
    EVT_MENU(+CommandId::SessionClose,  CommandManager::onSessionClose)
    EVT_MENU_RANGE(wxID_FILE1, wxID_FILE9, CommandManager::onFileHistory)

    // Edit
    EVT_MENU(+CommandId::Undo,           CommandManager::onUndo)
    EVT_MENU(+CommandId::Redo,           CommandManager::onRedo)
    EVT_MENU(+CommandId::Cut,            CommandManager::onCut)
    EVT_MENU(+CommandId::Copy,           CommandManager::onCopy)
    EVT_MENU(+CommandId::Paste,          CommandManager::onPaste)
    EVT_MENU(+CommandId::SelectAll,      CommandManager::onSelectAll)
    EVT_MENU(+CommandId::SelectLine,     CommandManager::onSelectLine)
    EVT_MENU(+CommandId::IndentIncrease, CommandManager::onIndentIncrease)
    EVT_MENU(+CommandId::IndentDecrease, CommandManager::onIndentDecrease)
    EVT_MENU(+CommandId::Comment,        CommandManager::onComment)
    EVT_MENU(+CommandId::Uncomment,      CommandManager::onUncomment)

    // Search
    EVT_MENU(+CommandId::Find,      CommandManager::onFind)
    EVT_MENU(+CommandId::FindNext,  CommandManager::onFindNext)
    EVT_MENU(+CommandId::Replace,   CommandManager::onReplace)
    EVT_MENU(+CommandId::GotoLine,  CommandManager::onGotoLine)

    // View
    EVT_MENU(+CommandId::Preferences, CommandManager::onSettings)
    EVT_MENU(+CommandId::Format,      CommandManager::onFormat)
    EVT_MENU(+CommandId::Reformat,    CommandManager::onReformat)
    EVT_MENU(+CommandId::Subs,        CommandManager::onSubs)
    EVT_MENU(+CommandId::Minimap,     CommandManager::onMinimap)
    EVT_MENU(+CommandId::CompilerLog, CommandManager::onCompilerLog)

    // Run
    EVT_MENU(+CommandId::Compile,       CommandManager::onCompile)
    EVT_MENU(+CommandId::CompileAndRun, CommandManager::onCompileAndRun)
    EVT_MENU(+CommandId::Run,           CommandManager::onRun)
    EVT_MENU(+CommandId::QuickRun,      CommandManager::onQuickRun)
    EVT_MENU(+CommandId::CompileFile,   CommandManager::onCompileFile)
    EVT_MENU(+CommandId::Rebuild,       CommandManager::onRebuild)
    EVT_MENU(+CommandId::Clean,         CommandManager::onClean)
    EVT_MENU(+CommandId::KillProcess,   CommandManager::onKillProcess)
    EVT_MENU(+CommandId::CmdPrompt,     CommandManager::onCmdPrompt)
    EVT_MENU(+CommandId::Parameters,    CommandManager::onParameters)

    // Help
    EVT_MENU(+CommandId::Help,         CommandManager::onHelp)
    EVT_MENU(+CommandId::CheckUpdates, CommandManager::onCheckUpdates)
    EVT_MENU(+CommandId::About,        CommandManager::onAbout)
    EVT_MENU_RANGE(+CommandId::ExternalLinkFirst, +CommandId::ExternalLinkLast, CommandManager::onExternalLink)
wxEND_EVENT_TABLE()
// clang-format on

CommandManager::CommandManager(Context& ctx)
: m_ctx(ctx) {
    // clang-format off
    addCommands({
        // Main menu entries
        CommandEntry { .name="menus.file",   .kind = wxITEM_DROPDOWN },
        CommandEntry { .name="menus.edit",   .kind = wxITEM_DROPDOWN },
        CommandEntry { .name="menus.search", .kind = wxITEM_DROPDOWN },
        CommandEntry { .name="menus.view",   .kind = wxITEM_DROPDOWN },
        CommandEntry { .name="menus.run",    .kind = wxITEM_DROPDOWN },
        CommandEntry { .name="menus.help",   .kind = wxITEM_DROPDOWN },
        // commands
        CommandEntry { .id = +CommandId::About,            .name="about" },
        CommandEntry { .id = +CommandId::Clean,            .name="clean" },
        CommandEntry { .id = +CommandId::Close,            .name="close" },
        CommandEntry { .id = +CommandId::CloseAll,         .name="closeAll" },
        CommandEntry { .id = +CommandId::CloseProject,     .name="closeProject", .enabled = false },
        CommandEntry { .id = +CommandId::CmdPrompt,        .name="cmdPrompt" },
        CommandEntry { .id = +CommandId::Comment,          .name="comment" },
        CommandEntry { .id = +CommandId::Compile,          .name="compile" },
        CommandEntry { .id = +CommandId::CompileAndRun,    .name="compileAndRun" },
        CommandEntry { .id = +CommandId::CompileFile,      .name="compileFile" },
        CommandEntry { .id = +CommandId::CompilerLog,      .name="compilerLog" },
        CommandEntry { .id = +CommandId::Configuration,    .name="configuration", .kind = wxITEM_DROPDOWN },
        CommandEntry { .id = +CommandId::Copy,             .name="copy" },
        CommandEntry { .id = +CommandId::CheckUpdates,     .name="checkUpdates" },
        CommandEntry { .id = +CommandId::Cut,              .name="cut" },
        CommandEntry { .id = +CommandId::FileHistory,      .name="fileHistory" },
        CommandEntry { .id = +CommandId::Find,             .name="find" },
        CommandEntry { .id = +CommandId::FindNext,         .name="findNext" },
        CommandEntry { .id = +CommandId::FindPrevious,     .name="findPrevious" },
        CommandEntry { .id = +CommandId::Format,           .name="format" },
        CommandEntry { .id = +CommandId::Reformat,         .name="reformat" },
        CommandEntry { .id = +CommandId::GotoLine,         .name="gotoLine" },
        CommandEntry { .id = +CommandId::Help,             .name="help"  },
        CommandEntry { .id = +CommandId::IndentDecrease,   .name="indentDec" },
        CommandEntry { .id = +CommandId::IndentIncrease,   .name="indentInc" },
        CommandEntry { .id = +CommandId::New,              .name="new" },
        CommandEntry { .id = +CommandId::NewProject,       .name="newProject" },
        CommandEntry { .id = +CommandId::NewWindow,        .name="newWindow" },
        CommandEntry { .id = +CommandId::Open,             .name="open" },
        CommandEntry { .id = +CommandId::Parameters,       .name="parameters" },
        CommandEntry { .id = +CommandId::Paste,            .name="paste" },
        CommandEntry { .id = +CommandId::Preferences,      .name="settings" },
        CommandEntry { .id = +CommandId::QuickRun,         .name="quickRun" },
        CommandEntry { .id = +CommandId::KillProcess,      .name="killProcess" },
        CommandEntry { .id = +CommandId::Quit,             .name="quit"  },
        CommandEntry { .id = +CommandId::Rebuild,          .name="rebuild" },
        CommandEntry { .id = +CommandId::RecentFiles,      .name="recentFiles", .kind = wxITEM_DROPDOWN },
        CommandEntry { .id = +CommandId::ClearRecentFiles, .name="clearRecentFiles" },
        CommandEntry { .id = +CommandId::Redo,             .name="redo" },
        CommandEntry { .id = +CommandId::Replace,          .name="replace" },
        CommandEntry { .id = +CommandId::Result,           .name="viewResult", .kind = wxITEM_CHECK },
        CommandEntry { .id = +CommandId::Browser,          .name="viewBrowser", .kind = wxITEM_CHECK },
        CommandEntry { .id = +CommandId::Minimap,          .name="viewMinimap", .kind = wxITEM_CHECK, .checked = true },
        CommandEntry { .id = +CommandId::Run,              .name="run" },
        CommandEntry { .id = +CommandId::Save,             .name="save" },
        CommandEntry { .id = +CommandId::SaveAll,          .name="saveAll" },
        CommandEntry { .id = +CommandId::SaveAs,           .name="saveAs" },
        CommandEntry { .id = +CommandId::SelectAll,        .name="selectAll" },
        CommandEntry { .id = +CommandId::SelectLine,       .name="selectLine" },
        CommandEntry { .id = +CommandId::SessionNew,       .name="sessionNew" },
        CommandEntry { .id = +CommandId::SessionSaveAs,    .name="sessionSaveAs", .enabled = false },
        CommandEntry { .id = +CommandId::SessionClose,     .name="sessionClose", .enabled = false },
        CommandEntry { .id = +CommandId::ShowExitCode,     .name="showExitCode", .kind = wxITEM_CHECK },
        CommandEntry { .id = +CommandId::Subs,             .name="viewSubs" },
        CommandEntry { .id = +CommandId::Uncomment,        .name="uncomment" },
        CommandEntry { .id = +CommandId::Undo,             .name="undo" },
    });
    // clang-format on
}

void CommandManager::initializeCommands() {
    auto& commands = m_ctx.getConfigManager().config()["commands"];
    for (auto& entry : m_namedCommands | std::views::values) {
        if (entry.kind == wxITEM_CHECK) {
            auto& node = commands[entry.name];
            if (const auto existing = node.as<bool>()) {
                entry.checked = *existing;
            } else {
                node = entry.checked;
            }
            entry.binds.push_back(&m_ctx.getConfigManager());
            entry.update();
        }
    }
}

void CommandManager::syncEditCommands(const Document* active) {
    const auto setForceDisabled = [this](const CommandId id, const bool state) {
        if (auto* entry = find(+id)) {
            entry->setForceDisabled(state);
        }
    };

    const auto* editor = (active != nullptr) ? active->getEditor() : nullptr;
    if (editor == nullptr) {
        // No editor — leave the broad enable to `applyState`; clear
        // every per-editor mask bit so previously-disabled commands
        // aren't stuck off.
        setForceDisabled(CommandId::Undo, false);
        setForceDisabled(CommandId::Redo, false);
        setForceDisabled(CommandId::Cut, false);
        setForceDisabled(CommandId::Copy, false);
        setForceDisabled(CommandId::Paste, false);
        setForceDisabled(CommandId::SelectAll, false);
        return;
    }

    const bool hasSelection = editor->GetSelectionEnd() > editor->GetSelectionStart();
    const bool hasText = editor->GetTextLength() > 0;
    const bool readOnly = editor->GetReadOnly();

    setForceDisabled(CommandId::Undo, !editor->CanUndo());
    setForceDisabled(CommandId::Redo, !editor->CanRedo());
    setForceDisabled(CommandId::Cut, !(hasSelection && !readOnly));
    setForceDisabled(CommandId::Copy, !hasSelection);
    setForceDisabled(CommandId::Paste, !editor->CanPaste());
    setForceDisabled(CommandId::SelectAll, !hasText);
}

void CommandManager::onAnyEvent(wxCommandEvent& event) {
    event.Skip();

    // Only an actual checked-state flip needs to repaint bound controls;
    // freeze just for that, not on every menu/toolbar click.
    auto* entry = find(event.GetId());
    if (entry == nullptr || entry->kind != wxITEM_CHECK || entry->checked == event.IsChecked()) {
        return;
    }
    const auto thaw = m_ctx.getUIManager().freeze();
    entry->setChecked(event.IsChecked());
}

void CommandManager::onAuiPaneClose(wxAuiManagerEvent& event) {
    for (auto& entry : m_namedCommands | std::views::values) {
        if (entry.kind != wxITEM_CHECK || entry.get<wxAuiManager>() == nullptr || entry.name != event.GetPane()->name) {
            continue;
        }
        entry.setChecked(false);
        entry.update();
        break;
    }
}

// region ---------- Event Handling ----------

void CommandManager::onNew(wxCommandEvent&) {
    m_ctx.getDocumentManager().newFile();
}

void CommandManager::onOpen(wxCommandEvent&) {
    m_ctx.getWorkspaceManager().openFile();
}

void CommandManager::onSave(wxCommandEvent&) {
    if (auto* doc = m_ctx.getDocumentManager().getActive()) {
        m_ctx.getDocumentManager().saveFile(*doc);
    }
}

void CommandManager::onSaveAs(wxCommandEvent&) {
    if (auto* doc = m_ctx.getDocumentManager().getActive()) {
        m_ctx.getDocumentManager().saveFileAs(*doc);
    }
}

void CommandManager::onSaveAll(wxCommandEvent&) {
    (void)m_ctx.getDocumentManager().saveAllFiles();
}

void CommandManager::onClose(wxCommandEvent&) {
    if (auto* doc = m_ctx.getDocumentManager().getActive()) {
        m_ctx.getDocumentManager().closeFile(*doc);
    }
}

void CommandManager::onCloseAll(wxCommandEvent&) {
    m_ctx.getDocumentManager().closeAllFiles();
}

void CommandManager::onNewProject(wxCommandEvent&) {
    m_ctx.getWorkspaceManager().newProject();
}

void CommandManager::onCloseProject(wxCommandEvent&) {
    m_ctx.getWorkspaceManager().closeProject();
}

void CommandManager::onNewWindow(wxCommandEvent&) {
    const auto exe = wxStandardPaths::Get().GetExecutablePath();
    wxExecute("\"" + exe + "\" --new-window");
}

void CommandManager::onQuit(wxCommandEvent&) {
    m_ctx.getUIManager().getMainFrame()->Close();
}

void CommandManager::onSessionNew(wxCommandEvent&) {
    m_ctx.getDocumentManager().newSession();
}

void CommandManager::onSessionSaveAs(wxCommandEvent&) {
    m_ctx.getDocumentManager().saveSessionAs();
}

void CommandManager::onSessionClose(wxCommandEvent&) {
    m_ctx.getDocumentManager().closeSession();
}

void CommandManager::onFileHistory(wxCommandEvent& event) {
    const auto idx = static_cast<size_t>(event.GetId() - wxID_FILE1);
    if (const auto file = m_ctx.getFileHistory().getFile(idx)) {
        m_ctx.getWorkspaceManager().openFile(*file);
    }
}

void CommandManager::onUndo(wxCommandEvent&) {
    if (auto* doc = m_ctx.getDocumentManager().getActive()) {
        doc->getEditor()->Undo();
    }
}

void CommandManager::onRedo(wxCommandEvent&) {
    if (auto* doc = m_ctx.getDocumentManager().getActive()) {
        doc->getEditor()->Redo();
    }
}

void CommandManager::onCut(wxCommandEvent&) {
    if (auto* doc = m_ctx.getDocumentManager().getActive()) {
        doc->getEditor()->Cut();
    }
}

void CommandManager::onCopy(wxCommandEvent&) {
    if (auto& log = m_ctx.getUIManager().getCompilerLog(); log.HasFocus()) {
        log.Copy();
    } else if (auto* doc = m_ctx.getDocumentManager().getActive()) {
        doc->getEditor()->Copy();
    }
}

void CommandManager::onPaste(wxCommandEvent&) {
    if (auto* doc = m_ctx.getDocumentManager().getActive()) {
        doc->getEditor()->Paste();
    }
}

void CommandManager::onSelectAll(wxCommandEvent&) {
    if (auto& log = m_ctx.getUIManager().getCompilerLog(); log.HasFocus()) {
        log.SelectAll();
    } else if (auto* doc = m_ctx.getDocumentManager().getActive()) {
        doc->getEditor()->SelectAll();
    }
}

void CommandManager::onSelectLine(wxCommandEvent&) {
    if (auto* doc = m_ctx.getDocumentManager().getActive()) {
        doc->getEditor()->selectLine();
    }
}

void CommandManager::onIndentIncrease(wxCommandEvent&) {
    if (auto* doc = m_ctx.getDocumentManager().getActive()) {
        doc->getEditor()->CmdKeyExecute(wxSTC_CMD_TAB);
    }
}

void CommandManager::onIndentDecrease(wxCommandEvent&) {
    if (auto* doc = m_ctx.getDocumentManager().getActive()) {
        doc->getEditor()->CmdKeyExecute(wxSTC_CMD_BACKTAB);
    }
}

void CommandManager::onComment(wxCommandEvent&) {
    if (auto* doc = m_ctx.getDocumentManager().getActive()) {
        doc->getEditor()->commentSelection();
    }
}

void CommandManager::onUncomment(wxCommandEvent&) {
    if (auto* doc = m_ctx.getDocumentManager().getActive()) {
        doc->getEditor()->uncommentSelection();
    }
}

void CommandManager::onFind(wxCommandEvent&) {
    m_ctx.getEditorSearchService().showFind();
}

void CommandManager::onFindNext(wxCommandEvent&) {
    m_ctx.getEditorSearchService().findNext();
}

void CommandManager::onReplace(wxCommandEvent&) {
    m_ctx.getEditorSearchService().showReplace();
}

void CommandManager::onGotoLine(wxCommandEvent&) {
    m_ctx.getEditorSearchService().gotoLine();
}

void CommandManager::onSettings(wxCommandEvent&) {
    SettingsDialog dlg(m_ctx.getUIManager().getMainFrame(), m_ctx);
    dlg.create();
    dlg.ShowModal();
}

void CommandManager::onFormat(wxCommandEvent&) {
    if (auto* doc = m_ctx.getDocumentManager().getActive(); doc != nullptr && doc->getEditor() != nullptr) {
        FormatDialog dlg(m_ctx.getUIManager().getMainFrame(), m_ctx, doc);
        dlg.create();
        dlg.ShowModal();
    }
}

void CommandManager::onReformat(wxCommandEvent&) {
    if (auto* doc = m_ctx.getDocumentManager().getActive(); doc != nullptr && doc->getEditor() != nullptr) {
        QuickFormat(m_ctx).run(*doc->getEditor());
    }
}

void CommandManager::onSubs(wxCommandEvent&) {
    m_ctx.getSideBarManager().showSymbolBrowser();
}

void CommandManager::onMinimap(wxCommandEvent& event) {
    m_ctx.getDocumentManager().setMinimapVisible(event.IsChecked());
}

void CommandManager::onCompilerLog(wxCommandEvent&) {
    m_ctx.getUIManager().showCompilerLog();
}

void CommandManager::onCompile(wxCommandEvent&) {
    m_ctx.getCompilerManager().compile();
}

void CommandManager::onCompileAndRun(wxCommandEvent&) {
    m_ctx.getCompilerManager().compileAndRun();
}

void CommandManager::onRun(wxCommandEvent&) {
    m_ctx.getCompilerManager().run();
}

void CommandManager::onQuickRun(wxCommandEvent&) {
    m_ctx.getCompilerManager().quickRun();
}

void CommandManager::onCompileFile(wxCommandEvent&) {
    m_ctx.getCompilerManager().compileFile();
}

void CommandManager::onRebuild(wxCommandEvent&) {
    m_ctx.getCompilerManager().rebuild();
}

void CommandManager::onClean(wxCommandEvent&) {
    m_ctx.getCompilerManager().clean();
}

void CommandManager::onKillProcess(wxCommandEvent&) {
    m_ctx.getCompilerManager().killProcess();
}

void CommandManager::onCmdPrompt(wxCommandEvent&) {
    const auto* doc = m_ctx.getDocumentManager().getActive();
    wxString dir;
    if (doc != nullptr && !doc->isNew()) {
        const auto parent = doc->getFilePath().parent_path();
        std::error_code ec;
        if (std::filesystem::is_directory(parent, ec)) {
            dir = toWxString(parent);
        }
    } else if (const auto* open = m_ctx.getWorkspaceManager().getProject(); doc == nullptr && open != nullptr) {
        dir = toWxString(open->getRoot()->path);
    }
    // Resolve which configuration's terminal launcher to invoke: the
    // active doc's or the open project's when there is one,
    // otherwise the catalog's active config. Fall back to the platform
    // default when the resolved terminal field is empty.
    const auto* project = m_ctx.getWorkspaceManager().getActiveProject();
    const auto& cfg = project != nullptr
                        ? project->getCompilerConfig(doc)
                        : m_ctx.getCompilerManager().catalog().resolveByPinnedSlug(std::nullopt);
    const auto terminal = cfg.terminal.IsEmpty() ? ConfigManager::getTerminal() : cfg.terminal;
    SystemShell::openTerminal(dir, terminal);
}

void CommandManager::onParameters(wxCommandEvent&) {
    auto* project = m_ctx.getWorkspaceManager().getActiveProject();
    if (project == nullptr) {
        return;
    }
    wxTextEntryDialog dlg(
        m_ctx.getUIManager().getMainFrame(),
        m_ctx.tr("dialogs.runParams.prompt"),
        m_ctx.tr("dialogs.runParams.title"),
        project->getParameters(),
        wxOK | wxCANCEL
    );
    if (dlg.ShowModal() == wxID_OK) {
        project->setParameters(dlg.GetValue());
    }
}

void CommandManager::onHelp(wxCommandEvent&) {
    m_ctx.getHelpManager().open();
}

void CommandManager::onCheckUpdates(wxCommandEvent&) {
    m_ctx.getUpdateManager().checkManual();
}

void CommandManager::onAbout(wxCommandEvent&) {
    AboutDialog dlg(m_ctx.getUIManager().getMainFrame(), m_ctx);
    dlg.create();
    dlg.ShowModal();
}

void CommandManager::onExternalLink(wxCommandEvent& event) {
    const auto it = m_externalLinks.find(event.GetId());
    if (it == m_externalLinks.end()) {
        return;
    }
    wxLaunchDefaultBrowser(it->second);
}

void CommandManager::clearExternalLinks() {
    m_externalLinks.clear();
}

auto CommandManager::registerExternalLink(const wxString& url) -> wxWindowID {
    constexpr auto first = +CommandId::ExternalLinkFirst;
    constexpr auto last = +CommandId::ExternalLinkLast;
    for (auto id = first; id <= last; ++id) {
        if (!m_externalLinks.contains(id)) {
            m_externalLinks.emplace(id, url);
            return id;
        }
    }
    return wxID_ANY;
}

// endregion

// region ---------- Command Handling ----------

void CommandManager::addCommands(const std::initializer_list<CommandEntry>& commands) {
    const auto size = m_namedCommands.size() + commands.size();
    m_namedCommands.reserve(size);
    m_idNames.reserve(size);
    for (const auto& cmd : commands) {
        const auto id = cmd.id == 0 || cmd.id == wxID_ANY ? wxNewId() : cmd.id;
        auto& entry = m_namedCommands[cmd.name] = cmd;
        entry.id = id;
        m_idNames[id] = cmd.name;
    }
}

auto CommandManager::find(const wxString& name) -> CommandEntry* {
    const auto iter = m_namedCommands.find(name);
    if (iter != m_namedCommands.end()) {
        return &iter->second;
    }
    return nullptr;
}

auto CommandManager::find(const wxString& name) const -> const CommandEntry* {
    const auto iter = m_namedCommands.find(name);
    if (iter != m_namedCommands.end()) {
        return &iter->second;
    }
    return nullptr;
}

auto CommandManager::find(const wxWindowID id) -> CommandEntry* {
    const auto iter = m_idNames.find(id);
    if (iter != m_idNames.end()) {
        return find(iter->second);
    }
    return nullptr;
}

auto CommandManager::find(const wxWindowID id) const -> const CommandEntry* {
    const auto iter = m_idNames.find(id);
    if (iter != m_idNames.end()) {
        return find(iter->second);
    }
    return nullptr;
}

// endregion

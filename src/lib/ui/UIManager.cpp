//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
// ReSharper disable CppMemberFunctionMayBeConst
#include "UIManager.hpp"
#include "CompilerLog.hpp"
#include "EncodingMenu.hpp"
#include "analyses/lexer/StyleLexer.hpp"
#include "app/Context.hpp"
#include "command/CommandId.hpp"
#include "command/CommandManager.hpp"
#include "compiler/CompilerConfigCatalog.hpp"
#include "compiler/CompilerManager.hpp"
#include "config/ConfigManager.hpp"
#include "config/FileHistory.hpp"
#include "document/Document.hpp"
#include "document/DocumentManager.hpp"
#include "document/DocumentNotebook.hpp"
#include "document/DocumentPath.hpp"
#include "document/DocumentTypeMenu.hpp"
#include "document/FileSession.hpp"
#include "editor/Editor.hpp"
#include "sidebar/SideBarManager.hpp"
#include "utilities/FileDropTarget.hpp"
#include "workspace/ProjectBase.hpp"
#include "workspace/WorkspaceManager.hpp"
#ifndef __WXMSW__
namespace XPM {
#include "appicon.xpm"
}
#endif
using namespace fbide;

namespace {
constexpr auto appName = "FBIde";
} // namespace

// clang-format off
wxBEGIN_EVENT_TABLE(UIManager, wxEvtHandler)
    EVT_CLOSE(UIManager::onClose)
wxEND_EVENT_TABLE()
// clang-format on

UIManager::UIManager(Context& ctx)
: m_ctx(ctx)
, m_statusBar(ctx)
, m_artProvider(std::make_unique<ArtiProvider>()) {}

UIManager::~UIManager() {
    if (m_frame != nullptr) {
        m_aui.UnInit();
    }
}

void UIManager::onClose(wxCloseEvent& event) {
    // Persist the open project's session (open documents, active tab, tree
    // state) while the editors and tree are still alive — prepareToQuit closes
    // them below.
    auto& workspace = m_ctx.getWorkspaceManager();
    workspace.saveProjectSession();
    workspace.pauseProjectSave(true);

    // Let DocumentManager handle unsaved documents
    if (!m_ctx.getDocumentManager().prepareToQuit()) {
        workspace.pauseProjectSave(false);
        event.Veto();
        return;
    }

    // Kill any in-flight compile/run before teardown. Otherwise the child
    // outlives its BuildTask: leaked + detached, and a late OnTerminate during
    // the shutdown event-drain would dereference the freed task.
    m_ctx.getCompilerManager().shutDown();

    // Release the filesystem watcher now, while the event loop is still alive.
    // It is owned via Context (destroyed only after the loop ends), and a
    // wxFileSystemWatcher torn down after the loop faults on its event source.
    m_ctx.getDocumentManager().shutdownWatcher();

    saveWindowGeometry();
    // Document tabs are gone at this point — the AUI perspective we
    // capture now reflects only persistent chrome (toolbars, sidebar,
    // output console) without any transient document state baked in.
    saveAuiPerspective();
    m_ctx.getConfigManager().save(ConfigManager::Category::Config);
    m_ctx.getFileHistory().save();

    // Clean up event handlers before frame destruction
    m_frame->RemoveEventHandler(this);
    m_frame->RemoveEventHandler(&m_ctx.getCommandManager());
    m_frame->Close();
}

void UIManager::saveWindowGeometry() {
    auto& window = m_ctx.getConfigManager().config()["window"];
    if (m_frame->IsMaximized() || m_frame->IsIconized()) {
        window["width"] = -1;
        window["height"] = -1;
        return;
    }
    int posX = 0;
    int posY = 0;
    int sizeW = 0;
    int sizeH = 0;
    m_frame->GetPosition(&posX, &posY);
    m_frame->GetSize(&sizeW, &sizeH);
    window["x"] = posX;
    window["y"] = posY;
    window["width"] = sizeW;
    window["height"] = sizeH;
}

void UIManager::createMainFrame() {
    m_frame = make_unowned<wxFrame>(nullptr, wxID_ANY, appName);
#ifdef __WXMSW__
    // Windows: build a multi-size bundle from the "appicon" .ico embedded by
    // app.rc so the title bar (16px) and taskbar (32px) each get a crisp frame.
    wxIconBundle icons;
    for (const int size : { 16, 24, 32, 48, 256 }) {
        icons.AddIcon(wxIcon("appicon", wxBITMAP_TYPE_ICO_RESOURCE, size, size));
    }
    m_frame->SetIcons(icons);
#else
    m_frame->SetIcon(wxICON(XPM::appicon));
#endif
    m_frame->PushEventHandler(this);
    m_frame->PushEventHandler(&m_ctx.getCommandManager());
    // wxWindow::SetDropTarget takes ownership and deletes on frame teardown.
    m_frame->SetDropTarget(make_unowned<FileDropTarget>(m_ctx).get());

    // Position and size from config
    const auto& window = m_ctx.getConfigManager().config().at("window");
    const int winW = window.get_or("width", wxDefaultSize.GetWidth());
    const int winH = window.get_or("height", wxDefaultSize.GetHeight());
    if (winW == -1 || winH == -1) {
        m_frame->Maximize();
    } else {
        m_frame->Move(
            window.get_or("x", wxDefaultPosition.x),
            window.get_or("y", wxDefaultPosition.y)
        );
        m_frame->SetSize(winW, winH);
    }

    // Initialize AUI manager. wxAuiManager's default art provider was
    // constructed when this UIManager was instantiated — well before
    // App::initAppearance had a chance to set the dark/light mode —
    // so its cached wxSystemSettings palette is stale. Refresh it
    // here, after appearance has been applied. The same applies to
    // any wxAuiNotebook / wxAuiToolBar art created later;
    // refreshAuiArt() walks them all once the layout is built.
    m_aui.SetFlags(wxAUI_MGR_LIVE_RESIZE | wxAUI_MGR_DEFAULT);
    m_aui.SetManagedWindow(m_frame);
    if (auto* art = m_aui.GetArtProvider()) {
        art->UpdateColoursFromSystem();
    }

    configureMenuBar();
    configureToolBar();
    createStatusBar();
    createLayout();
    m_ctx.getCommandManager().initializeCommands();

    refreshAuiArt();

    // Restore the dock layout the user left the IDE in last session.
    // Must happen AFTER every pane has been added (toolbar, notebook,
    // sidebar, console) so pane lookup by name succeeds.
    loadAuiPerspective();

    // Initial command state: no active document and no active project,
    // so both sync passes disable everything that needs them.
    syncDocCommands();
    syncBuildCommands();
    // Honour the `commands.configurationInStatusBar` preference up-front
    // so the chrome matches the user's choice the moment the window
    // appears.
    refreshConfigurationDisplay();
    m_aui.Update();

    // Create the compiler log dialog up-front, hidden. BuildTask
    // populates it as soon as compilation starts, so showing the
    // dialog later only flips visibility — content is already there.
    m_compilerLog = make_unowned<CompilerLog>(m_frame, m_ctx.tr("dialogs.log.title"));
    m_compilerLog->create(m_ctx);
    m_compilerLog->Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& event) {
        // Hide instead of destroy on a normal (vetoable) user close, but let
        // a forced close through — e.g. the macOS dock "Quit", which walks
        // every top-level window: vetoing it there crashes the shutdown.
        if (!event.CanVeto()) {
            event.Skip();
            return;
        }
        event.Veto();
        m_compilerLog->Hide();
    });

    m_frame->Show();
}

void UIManager::saveAuiPerspective() {
    // Called on close, after DocumentManager::prepareToQuit has closed
    // every editor tab — the perspective at this point describes only
    // the persistent chrome (toolbars, sidebar, output console) with
    // no transient document state baked in.
    auto& aui = m_ctx.getConfigManager().config()["aui"];
    aui["perspective"] = m_aui.SavePerspective();
}

void UIManager::loadAuiPerspective() {
    const auto perspective = m_ctx.getConfigManager().config().get_or("aui.perspective", "");
    if (perspective.IsEmpty()) {
        return;
    }
    // update=false: defer the visual refresh — the createMainFrame
    // caller invokes m_aui.Update() once for both the restored layout
    // and any state changes that happened earlier.
    m_aui.LoadPerspective(perspective, false);
    resetToolbarSize();
}

void UIManager::resetToolbarSize() {
    wxAuiPaneInfo& pane = m_aui.GetPane(m_auiToolbar);
    if (!pane.IsOk())
        return;

    const wxSize hintSize = m_auiToolbar->GetHintSize(pane.dock_direction);
    if (pane.best_size != hintSize) {
        pane.best_size = hintSize;
        pane.floating_size = wxDefaultSize;
    }
    m_auiToolbar->Update();
    m_aui.Update();
}

void UIManager::refreshAuiArt() const {
    // Walk every AUI-managed widget that has a colour-cached art
    // provider and ask it to re-read wxSystemSettings. Keeps light /
    // dark mode in sync across panes after a SetAppearance call.
    if (auto* art = m_aui.GetArtProvider()) {
        art->UpdateColoursFromSystem();
    }
    if (auto* art = m_ctx.getDocumentManager().notebook().GetArtProvider()) {
        art->UpdateColoursFromSystem();
    }
    if (m_sideBar != nullptr) {
        if (auto* art = m_sideBar->GetArtProvider()) {
            art->UpdateColoursFromSystem();
        }
    }
    if (m_auiToolbar != nullptr) {
        if (auto* art = m_auiToolbar->GetArtProvider()) {
            art->UpdateColoursFromSystem();
        }
    }
}

void UIManager::configureMenuBar() {
    try {
        auto& cmd = m_ctx.getCommandManager();
        auto& cfg = m_ctx.getConfigManager();
        const auto& menus = cfg.layout().at("menus");
        const auto& localeMenus = cfg.locale().at("menus");

        const bool createMenus = m_frame->GetMenuBar() == nullptr;
        const auto menuBar = createMenus ? make_unowned<wxMenuBar>() : m_frame->GetMenuBar();

        for (const auto& key : menus.asArray()) {
            if (key.empty()) {
                continue;
            }
            auto* entry = cmd.find("menus." + key);
            if (entry == nullptr) {
                wxLogError("Unknown menu '%s'", key);
                continue;
            }
            const auto name = localeMenus.get_or(key, "");
            auto menu = entry->get<wxMenu>();
            if (menu == nullptr) {
                menu = make_unowned<wxMenu>();
                entry->binds.push_back(menu);
                menuBar->Append(menu, name);
            } else {
                for (std::size_t idx = 0; idx < menuBar->GetMenuCount(); idx++) {
                    if (menuBar->GetMenu(idx) == menu) {
                        menuBar->SetMenuLabel(idx, name);
                        break;
                    }
                }
            }
            configureMenuItems(menu, key, createMenus);
        }

        if (createMenus) {
            if (auto* menu = cmd.find<wxMenu>(+CommandId::RecentFiles)) {
                auto& history = m_ctx.getFileHistory().getHistory();
                history.UseMenu(menu);
                history.AddFilesToMenu();
            }
            m_frame->SetMenuBar(menuBar);
        } else {
            menuBar->Update();
        }
    } catch (const std::exception& ex) {
        wxLogError("Invalid layout config for menus: %s", ex.what());
    }
}

void UIManager::configureMenuItems(wxMenu* menu, const wxString& id, const bool addSeparators) {
    try {
        auto& cmd = m_ctx.getCommandManager();
        auto& cfg = m_ctx.getConfigManager();
        const auto& items = cfg.layout().at("menu").at(id);
        const auto& commands = cfg.locale().at("commands");
        const auto& shortcuts = cfg.shortcuts().at("commands");

        for (const auto& key : items.asArray()) {
            if (key == "-") {
                if (addSeparators) {
                    menu->AppendSeparator();
                }
                continue;
            }

            if (key == "externalLinks") {
                generateExternalLinks(menu);
                continue;
            }

            auto* entry = cmd.find(key);
            if (entry == nullptr) {
                wxLogError("Unknown command '%s'", key);
                continue;
            }

            const auto& locale = commands.at(key);
            auto name = locale.get_or("name", "");
            const auto help = locale.get_or("help", "");

            if (const auto shortcut = shortcuts.get_or(key, ""); not shortcut.empty()) {
                name += "\t" + shortcut;
            }

            if (auto* tool = entry->get<wxMenuItem>()) {
                tool->SetItemLabel(name);
                tool->SetHelp(help);
            } else {
                wxMenu* submenu = nullptr;
                wxItemKind kind = entry->kind;
                if (entry->kind == wxITEM_DROPDOWN) {
                    submenu = entry->get<wxMenu>();
                    if (submenu == nullptr) {
                        submenu = make_unowned<wxMenu>();
                        entry->binds.push_back(submenu);
                    }
                    kind = wxITEM_NORMAL;
                }
                tool = make_unowned<wxMenuItem>(menu, entry->id, name, help, kind, submenu);
                entry->binds.push_back(tool);
                menu->Append(tool);
                // Apply the entry's initial broad-enabled gate (e.g. a command
                // declared `.enabled = false`). A fresh wxMenuItem is enabled by
                // default, so without this such a command would start clickable.
                tool->Enable(entry->isEnabled());
            }

            // traverse subfolder?
            if (auto* submenu = entry->get<wxMenu>()) {
                configureMenuItems(submenu, entry->name, addSeparators);
            }
        }
    } catch (const std::exception& ex) {
        wxLogError("Failed to configure menu '%s': %s", id, ex.what());
    }
}

void UIManager::generateExternalLinks(wxMenu* menu) {
    auto& cmd = m_ctx.getCommandManager();
    auto& cfg = m_ctx.getConfigManager();

    for (wxMenuItem* item : m_externalLinkItems) {
        if (item != nullptr) {
            menu->Destroy(item);
        }
    }
    m_externalLinkItems.clear();
    cmd.clearExternalLinks();

    const auto& urls = cfg.config().at("help.external");
    if (!urls.isTable()) {
        return;
    }
    const auto& labels = cfg.locale().at("help.external");

    for (const auto& [key, value] : urls.entries()) {
        const auto url = value->value_or(wxString {});
        if (url.empty()) {
            wxLogWarning("External link '%s' has empty URL", key);
            continue;
        }
        const auto id = cmd.registerExternalLink(url);
        if (id == wxID_ANY) {
            wxLogWarning("External link slot exhausted, '%s' skipped", key);
            break;
        }
        const auto label = labels.get_or(key, url);
        wxMenuItem* item = make_unowned<wxMenuItem>(menu, id, label, url);
        menu->Append(item);
        m_externalLinkItems.push_back(item);
    }
}

void UIManager::configureToolBar() {
    try {
        auto& cmd = m_ctx.getCommandManager();
        auto& cfg = m_ctx.getConfigManager();
        const auto& items = cfg.layout().at("toolbar");
        const auto& commands = cfg.locale().at("commands");

        // The configuration combobox is one of two mutually exclusive
        // surfaces — when the user routes configurations to the status
        // bar, the combobox is omitted entirely rather than created and
        // hidden.
        const bool inStatusBar = cfg.config().get_or("commands.configurationInStatusBar", false);
        const bool firstBuild = (m_auiToolbar == nullptr);

        if (firstBuild) {
            m_auiToolbar = make_unowned<wxAuiToolBar>(
                m_frame, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                wxAUI_TB_DEFAULT_STYLE | wxAUI_TB_GRIPPER | wxAUI_TB_OVERFLOW
            );
        } else {
            // Rebuild in place (the preference toggled at runtime). Drop
            // the combobox and every tool, then re-add from layout below
            // so the combobox lands at its layout position — wxAuiToolBar
            // has no positional insert. Command→toolbar binds stay valid
            // (same toolbar object, same tool ids re-added), so we re-sync
            // each tool's state via update() instead of re-pushing binds.
            m_ctx.getCompilerManager().destroyConfigurationCombos();
            m_auiToolbar->Clear();
        }

        for (const auto& key : items.asArray()) {
            if (key == "-") {
                m_auiToolbar->AddSeparator();
                continue;
            }

            auto* entry = cmd.find(key);
            if (entry == nullptr) {
                wxLogError("Unknown command '%s'", key);
                continue;
            }

            const auto& locale = commands.at(key);
            auto name = locale.get_or("name", "");
            name.Replace("&", "");
            const auto help = locale.get_or("help", "");

            // Configuration is a custom control (combobox), not a tool
            // button, and only present in the toolbar-hosted mode.
            // CompilerManager owns the widget; UIManager just hosts it.
            if (entry->id == +CommandId::Configuration && entry->kind == wxITEM_DROPDOWN) {
                // Combobox only goes in when (a) the user wants
                // configurations on the toolbar and (b) the catalog
                // actually has at least one menu-visible config — an
                // empty combobox is just dead toolbar real estate.
                if (!inStatusBar && !m_ctx.getCompilerManager().catalog().menuConfigs().empty()) {
                    m_auiToolbar->AddControl(
                        m_ctx.getCompilerManager().createConfigurationCombo(m_auiToolbar),
                        name
                    );
                }
                // The profile has no entry of its own in the layout, so that it is
                // there with a layout the user made before there were projects.
                if (!inStatusBar && m_ctx.getWorkspaceManager().getProject() != nullptr) {
                    m_auiToolbar->AddControl(m_ctx.getCompilerManager().createProfileCombo(m_auiToolbar));
                }
                continue;
            }

            const auto bitmap = m_artProvider->getBitmap(static_cast<CommandId>(entry->id));
            if (!bitmap.IsOk()) {
                wxLogWarning("No toolbar icon for command '%s'", key);
                continue;
            }

            m_auiToolbar->AddTool(entry->id, name, bitmap, help, entry->kind);
            m_auiToolbar->SetToolLongHelp(entry->id, help);
            if (firstBuild) {
                entry->binds.push_back(m_auiToolbar);
            } else {
                // Re-sync enabled / checked onto the freshly re-added tool.
                entry->update();
            }
        }

        m_auiToolbar->Realize();
        if (firstBuild) {
            m_aui.AddPane(
                m_auiToolbar,
                wxAuiPaneInfo()
                    .Name("toolbar")
                    .ToolbarPane()
                    .Top()
                    .Gripper(false)
                    .CaptionVisible(false)
                    .DockFixed(true)
                    .CloseButton(false)
                    .PaneBorder(false)
            );
        } else {
            resetToolbarSize();
        }
    } catch (const std::exception& ex) {
        wxLogError("Invalid layout config for toolbar: %s", ex.what());
    }
}

void UIManager::createStatusBar() {
    m_statusBar.create(m_frame);
}

void UIManager::refreshConfigurationDisplay() {
    const bool inStatusBar = m_ctx.getConfigManager().config().get_or("commands.configurationInStatusBar", false);
    const bool hasMenuConfigs = !m_ctx.getCompilerManager().catalog().menuConfigs().empty();
    // Combobox should exist exactly when (toolbar-hosted mode) AND
    // (there's something to pick). Rebuild the toolbar whenever the
    // current state diverges from this — covers both the pref toggle
    // and the catalog-emptied / catalog-refilled transitions.
    const bool comboWanted = !inStatusBar && hasMenuConfigs;
    const bool profileWanted = !inStatusBar && m_ctx.getWorkspaceManager().getProject() != nullptr;
    const auto& compiler = m_ctx.getCompilerManager();
    if (compiler.hasConfigurationCombo() != comboWanted || compiler.hasProfileCombo() != profileWanted) {
        configureToolBar();
    }
    m_statusBar.applyPreference();
}

void UIManager::createLayout() {
    // Document notebook (centre). Owned by the wx tree, managed by
    // DocumentManager via Unowned<DocumentNotebook>; UIManager just
    // docks it here and never touches it again.
    auto& documentNotebook = m_ctx.getDocumentManager().createNotebook(m_frame);
    m_aui.AddPane(
        &documentNotebook,
        wxAuiPaneInfo()
            .Name("notebook")
            .CenterPane()
            .PaneBorder(false)
    );

    // Console / output pane (bottom, hidden by default)
    m_console = make_unowned<OutputConsole>(m_frame.get(), m_ctx);
    m_console->create();

    auto* entry = m_ctx.getCommandManager().find(+CommandId::Result);
    if (entry == nullptr) {
        wxLogError("Entry is missing for the result console");
        return;
    }
    m_aui.AddPane(
        m_console,
        wxAuiPaneInfo()
            .Name(entry->name)
            .Caption(m_ctx.tr("panels.results.title"))
            .Bottom()
            .BestSize(-1, 150)
            .MinSize(-1, 50)
            .Hide()
    );

    // This is safe, wx stores panes as heap allocated objects.
    entry->binds.push_back(&m_aui);

    // Sidebar (Browser) pane (left, hidden by default)
    m_sideBar = make_unowned<wxAuiNotebook>(
        m_frame, wxID_ANY,
        wxDefaultPosition, wxDefaultSize,
        wxAUI_NB_TOP | wxAUI_NB_SCROLL_BUTTONS
    );

    auto* browserEntry = m_ctx.getCommandManager().find(+CommandId::Browser);
    if (browserEntry == nullptr) {
        wxLogError("Entry is missing for the browser sidebar");
        return;
    }
    m_aui.AddPane(
        m_sideBar.get(),
        wxAuiPaneInfo()
            .Name(SideBarManager::kBrowserPaneName)
            .Caption(m_ctx.tr("sidebar.title"))
            .Left()
            .BestSize(220, -1)
            .Hide()
    );
    browserEntry->binds.push_back(&m_aui);
    m_ctx.getSideBarManager().attach(m_sideBar.get());
}

void UIManager::syncDocCommands() {
    const auto* doc = m_ctx.getDocumentManager().getActive();

    // Broad gate: every non-build mutable command requires an active
    // document. No doc → disable the lot.
    const bool hasDoc = doc != nullptr;
    for (const auto id : mutableIds) {
        setEnabled(id, hasDoc);
    }

    // FB-only edit operations (Comment / Uncomment / Format / Subs)
    // only make sense on a FreeBASIC buffer — disable when the active
    // document is some other type.
    if (hasDoc && doc->getType() != DocumentType::FreeBASIC) {
        for (const auto id : kFreeBasicEditCommandIds) {
            setEnabled(id, false);
        }
    }

    // Fine-grained Undo / Redo / Cut / Copy / Paste / SelectAll mask
    // (CanUndo, has selection, clipboard contents, …) runs after the
    // broad enable so the mask isn't stomped.
    m_ctx.getDocumentManager().syncEditCommands();
}

void UIManager::syncBuildCommands() {
    const auto* project = m_ctx.getWorkspaceManager().getActiveProject();
    for (const auto id : kBuildToolCommandIds) {
        setEnabled(id, project != nullptr);
    }

    // Compiler in flight: build set frozen, KillProcess is the only
    // route out. Overrides project capabilities.
    if (m_compilerState != UIState::None) {
        for (const auto id : kBuildCommandIds) {
            setEnabled(id, false);
        }
        setEnabled(CommandId::KillProcess, true);
        return;
    }

    // Compiler idle: every build command reflects the active project's
    // declared capabilities. No active project → all build commands
    // disabled.
    setEnabled(CommandId::KillProcess, false);
    const std::uint8_t caps = project != nullptr ? project->getCapabilities() : 0U;
    setEnabled(CommandId::Compile, (caps & +ProjectBase::Capability::Compile) != 0);
    setEnabled(CommandId::CompileAndRun, (caps & +ProjectBase::Capability::CompileAndRun) != 0);
    setEnabled(CommandId::Run, (caps & +ProjectBase::Capability::Run) != 0);
    setEnabled(CommandId::QuickRun, (caps & +ProjectBase::Capability::QuickRun) != 0);
    setEnabled(CommandId::Rebuild, (caps & +ProjectBase::Capability::Rebuild) != 0);
    setEnabled(CommandId::Clean, (caps & +ProjectBase::Capability::Rebuild) != 0);
    const bool isSource = m_ctx.getCompilerManager().getActiveSource() != nullptr;
    setEnabled(CommandId::CompileFile, isSource && (caps & +ProjectBase::Capability::CompileFile) != 0);
}

void UIManager::syncProjectCommands() {
    setEnabled(CommandId::CloseProject, m_ctx.getWorkspaceManager().getProject() != nullptr);
}

void UIManager::setCompilerState(const UIState state) {
    m_compilerState = state;
    syncBuildCommands();
}

void UIManager::showConsole(const bool show) {
    if (auto* entry = m_ctx.getCommandManager().find(+CommandId::Result)) {
        entry->setChecked(show);
    }
}

void UIManager::syncConsoleState(const bool visible) const {
    if (auto* item = m_ctx.getCommandManager().find(+CommandId::Result)) {
        // CommandEntry::setChecked walks every bound control (menu,
        // toolbar tool, AUI toolbar tool) — no toolbar-specific
        // Realize / Refresh poke needed here any more.
        item->setChecked(visible);
    }
}

auto UIManager::getCompilerLog() -> CompilerLog& {
    return *m_compilerLog;
}

auto UIManager::freeze() -> FreezeLock {
    return FreezeLock { m_frame };
}

void UIManager::updateTitle() {
    // "FBIde[ - <session>][ - <document>]", assembled from the live active
    // session and the active document.
    const auto& docManager = m_ctx.getDocumentManager();

    // the session name
    wxString sessionName;
    if (const auto* session = docManager.getSession()) {
        sessionName = session->getName();
    }

    // active document
    wxString docName;
    if (const auto* doc = docManager.getActive()) {
        docName = doc->getFrameTitle(); // carries the owning project's name
    }

    wxString full = appName;
    if (not sessionName.empty()) {
        if (not docName.empty()) {
            full += wxString::Format(" - <%s> %s", sessionName, docName);
        } else {
            full += wxString::Format(" - <%s>", sessionName);
        }
    } else if (not docName.empty()) {
        full += wxString::Format(" - %s", docName);
    }

    m_frame->SetTitle(full);
}

void UIManager::clearDocumentStatus() {
    // Through the handler rather than hardcoded field indices — the
    // configuration-in-status-bar layout shifts the cells.
    m_statusBar.clearDocumentFields();
}

void UIManager::setEnabled(const CommandId id, const bool enabled) const {
    // Route every state change through CommandEntry. The entry's
    // visitor handles each bound control type (menu item, AUI toolbar
    // tool), so this loop stays control-agnostic.
    if (auto* entry = m_ctx.getCommandManager().find(+id); entry != nullptr) {
        entry->setEnabled(enabled);
    }
}

void UIManager::updateSettings() {
    const auto thaw = freeze();

    // Rebuild the shared FB keyword tables from the updated settings before
    // re-applying to editors — their recolour then sees the new keywords.
    lexer::setFbKeywords(m_ctx.getConfigManager().keywords().at("groups"));

    // Keyword completions are global, not per-editor — rebuild once here rather
    // than once per editor in the loop below.
    m_ctx.getDocumentManager().rebuildKeywordCompletions();

    // Reapply settings to all open editors
    for (auto* doc : m_ctx.getWorkspaceManager().documents()) {
        doc->updateSettings();
    }
    // Start/stop the auto-reload watcher if its toggle changed.
    m_ctx.getDocumentManager().refreshAutoReload();
    refreshConfigurationDisplay();
}

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ProjectTreeView.hpp"
#include "DragLabel.hpp"
#include "FileIcons.hpp"
#include "app/Context.hpp"
#include "config/ConfigManager.hpp"
#include "document/Document.hpp"
#include "document/DocumentManager.hpp"
#include "document/DocumentPath.hpp"
#include "editor/Editor.hpp"
#include "ui/UIManager.hpp"
#include "workspace/ProjectSession.hpp"
#include "workspace/WorkspaceManager.hpp"
#include "workspace/settings/ProjectSettingsDialog.hpp"
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

using namespace fbide;

namespace {
/// Id range for the per-action context-menu items (one id per `Action`), after
/// the shared ones. `Settings` is the last `Project::Action`.
constexpr int kMenuActionBase = FileActions::OwnerFirst;
constexpr int kMenuActionLast = kMenuActionBase + static_cast<int>(Project::Action::Settings);

/// How often a drag checks for scrolling and for a folder to open.
constexpr int kDragTickMs = 100;
/// How long the mouse must rest on a closed folder to open it.
constexpr int kOpenFolderTicks = 7;

/// Colours for the names of missing files, on a light and on a dark background.
constexpr unsigned long kMissingOnLight = 0x2828C8; // 0xBBGGRR
constexpr unsigned long kMissingOnDark = 0x7878FF;

/// Extension that a file gets when the user didn't type one.
auto extensionFor(const Project::Action kind) -> wxString {
    return kind == Project::Action::AddHeaderFile ? ".bi" : ".bas";
}

constexpr auto menuId(const Project::Action action) -> int {
    return kMenuActionBase + static_cast<int>(action);
}

/// Leave only what works on a file or folder that is not on disk: Remove, the
/// build settings, and the submenu that copies its path.
void disableDiskItems(const wxMenu& menu) {
    constexpr std::array kept {
        menuId(Project::Action::Remove), menuId(Project::Action::SetMainFile), menuId(Project::Action::ExcludeFromBuild)
    };
    for (auto* item : menu.GetMenuItems()) {
        if (!item->IsSeparator() && !item->IsSubMenu() && std::ranges::find(kept, item->GetId()) == kept.end()) {
            item->Enable(false);
        }
    }
}
} // namespace

// clang-format off
wxBEGIN_EVENT_TABLE(ProjectTreeView, wxTreeCtrl)
    EVT_TREE_ITEM_ACTIVATED(wxID_ANY, ProjectTreeView::onItemActivated)
    EVT_TREE_ITEM_MENU(wxID_ANY, ProjectTreeView::onItemMenu)
    EVT_TREE_ITEM_EXPANDED(wxID_ANY, ProjectTreeView::onStateChanged)
    EVT_TREE_ITEM_COLLAPSED(wxID_ANY, ProjectTreeView::onStateChanged)
    EVT_TREE_SEL_CHANGED(wxID_ANY, ProjectTreeView::onStateChanged)
    EVT_TREE_BEGIN_LABEL_EDIT(wxID_ANY, ProjectTreeView::onBeginLabelEdit)
    EVT_TREE_END_LABEL_EDIT(wxID_ANY, ProjectTreeView::onEndLabelEdit)
    EVT_TREE_BEGIN_DRAG(wxID_ANY, ProjectTreeView::onBeginDrag)
    EVT_MOTION(ProjectTreeView::onMouseMove)
    EVT_LEFT_UP(ProjectTreeView::onLeftUp)
    EVT_KEY_DOWN(ProjectTreeView::onKeyDown)
    EVT_MOUSE_CAPTURE_LOST(ProjectTreeView::onCaptureLost)
    EVT_MENU_RANGE(FileActions::First, kMenuActionLast, ProjectTreeView::onMenuAction)
    EVT_CHAR_HOOK(ProjectTreeView::onCharHook)
wxEND_EVENT_TABLE()
// clang-format on

ProjectTreeView::ProjectTreeView(wxWindow* parent, Context& ctx, Project& project)
: wxTreeCtrl(
      parent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
      wxTR_HAS_BUTTONS | wxTR_LINES_AT_ROOT | wxTR_FULL_ROW_HIGHLIGHT | wxTR_EDIT_LABELS
  )
, m_ctx(ctx)
, m_project(project)
, m_actions(ctx, this) {
    SetImageList(FileIcons::images());
    m_dragTimer.Bind(wxEVT_TIMER, &ProjectTreeView::onDragTimer, this);
    wxTheApp->Bind(wxEVT_ACTIVATE_APP, &ProjectTreeView::onActivateApp, this);
    sync();
    Expand(GetRootItem());
    restoreSession();
}

ProjectTreeView::~ProjectTreeView() {
    wxTheApp->Unbind(wxEVT_ACTIVATE_APP, &ProjectTreeView::onActivateApp, this);
    endDrag(); // a window must not be destroyed while it has the mouse
}

void ProjectTreeView::restoreSession() {
    const auto* session = m_project.session();
    if (session == nullptr) {
        return;
    }
    for (const auto id : session->expandedFolders()) {
        if (const auto it = m_nodeToItem.find(id); it != m_nodeToItem.end()) {
            Expand(it->second);
        }
    }
    if (const auto it = m_nodeToItem.find(session->selectedNode()); it != m_nodeToItem.end()) {
        SelectItem(it->second);
    }
}

void ProjectTreeView::captureSession() {
    auto* session = m_project.session();
    if (session == nullptr) {
        return;
    }
    const auto* root = m_project.getRoot();
    std::vector<Node::Id> expanded;
    collectExpanded(*root, expanded);
    session->setExpandedFolders(expanded);

    // The root gets a new id each time the project is loaded.
    const auto* selected = nodeFor(GetSelection());
    session->setSelectedNode(selected != nullptr && selected != root ? selected->id : Node::Id {});
}

// --- items -----------------------------------------------------------------

void ProjectTreeView::sync() {
    endDrag();
    discardDraft();
    const auto& root = *m_project.getRoot();
    std::vector<Node::Id> expanded;
    collectExpanded(root, expanded);
    const auto* selected = nodeFor(GetSelection());
    readFileStates();

    const FreezeLock freeze { this };
    if (!GetRootItem().IsOk()) {
        const auto item = AddRoot(wxEmptyString);
        m_itemToNode[item.GetID()] = root.id;
        m_nodeToItem[root.id] = item;
    }
    updateItem(GetRootItem(), root);
    syncChildren(GetRootItem(), root);

    // Items that moved to another place are new ones.
    for (const auto id : expanded) {
        if (const auto it = m_nodeToItem.find(id); it != m_nodeToItem.end() && ItemHasChildren(it->second)) {
            Expand(it->second);
        }
    }
    if (selected != nullptr && GetSelection() != itemFor(*selected)) {
        reveal(*selected);
    }
}

void ProjectTreeView::syncChildren(const wxTreeItemId& item, const Node& folder) {
    wxTreeItemIdValue cookie = nullptr;
    for (auto child = GetFirstChild(item, cookie); child.IsOk();) {
        const auto next = GetNextSibling(child);
        if (const auto* node = nodeFor(child); node == nullptr || node->parent != &folder) {
            removeItem(child);
        }
        child = next;
    }

    // Walk the nodes along with the items, which are in the order they had
    // before. An item that isn't next in line moves here.
    std::size_t index = 0;
    auto next = GetFirstChild(item, cookie);
    for (const auto* node : folder.getFolder()->children) {
        auto child = itemFor(*node);
        if (child.IsOk() && child == next) {
            next = GetNextSibling(next);
        } else {
            if (child.IsOk()) {
                removeItem(child);
            }
            child = next.IsOk() ? InsertItem(item, index, wxEmptyString) : AppendItem(item, wxEmptyString);
            m_itemToNode[child.GetID()] = node->id;
            m_nodeToItem[node->id] = child;
        }
        updateItem(child, *node);
        if (node->isFolder()) {
            syncChildren(child, *node);
        }
        index++;
    }
}

void ProjectTreeView::updateItem(const wxTreeItemId& item, const Node& node) {
    // The root shows the project's name; other nodes show their file/folder name.
    if (const auto label = &node == m_project.getRoot() ? m_project.getName() : node.name(); GetItemText(item) != label) {
        SetItemText(item, label);
    }
    if (const auto icon = iconFor(node); GetItemImage(item) != icon) {
        SetItemImage(item, icon);
        if (node.isFolder() && node.parent != nullptr) {
            SetItemImage(item, m_missing.contains(node.id) ? icon : FileIcons::folder(true), wxTreeItemIcon_Expanded);
        }
    }
    if (const auto colour = colourFor(node); GetItemTextColour(item) != colour) {
        SetItemTextColour(item, colour);
    }
    if (const bool isMain = node.id == m_mainFile; IsBold(item) != isMain) {
        SetItemBold(item, isMain);
    }
}

auto ProjectTreeView::colourFor(const Node& node) const -> wxColour {
    if (m_missing.contains(node.id)) {
        const bool isDark = GetBackgroundColour().GetLuminance() < 0.5;
        return wxColour(isDark ? kMissingOnDark : kMissingOnLight);
    }
    const bool isBuilt = Project::isSource(node) ? m_modules.contains(node.id) : !m_project.isExcluded(&node) || !(node.isFolder() || Project::isResource(node));
    return isBuilt ? wxNullColour : wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT);
}

void ProjectTreeView::readFileStates() {
    m_missing = m_project.findMissing();
    const auto modules = m_project.getModules();
    m_modules.clear();
    for (const auto* file : modules) {
        m_modules.insert(file->id);
    }
    const auto* main = m_project.getMainFile(modules);
    m_mainFile = main != nullptr ? main->id : Node::Id {};
}

void ProjectTreeView::updateFileStates() {
    readFileStates();
    for (const auto& [id, item] : m_nodeToItem) {
        if (const auto* node = m_project.findNode(id)) {
            updateItem(item, *node);
        }
    }
}

void ProjectTreeView::onFileSaved() {
    if (!std::exchange(m_updatePending, true)) {
        // Dropped when the tree is destroyed, which is before the project is.
        CallAfter([this] {
            m_updatePending = false;
            updateFileStates();
        });
    }
}

void ProjectTreeView::onActivateApp(wxActivateEvent& event) {
    event.Skip();
    if (event.GetActive()) {
        updateFileStates();
    }
}

void ProjectTreeView::removeItem(const wxTreeItemId& item) {
    unmapItem(item);
    Delete(item);
}

void ProjectTreeView::unmapItem(const wxTreeItemId& item) {
    if (const auto it = m_itemToNode.find(item.GetID()); it != m_itemToNode.end()) {
        m_nodeToItem.erase(it->second);
        m_itemToNode.erase(it);
    }
    wxTreeItemIdValue cookie = nullptr;
    for (auto child = GetFirstChild(item, cookie); child.IsOk(); child = GetNextChild(item, cookie)) {
        unmapItem(child);
    }
}

void ProjectTreeView::collectExpanded(const Node& folder, std::vector<Node::Id>& ids) const {
    for (const auto* child : folder.getFolder()->children) {
        if (child->isFolder()) {
            if (const auto item = itemFor(*child); item.IsOk() && IsExpanded(item)) {
                ids.push_back(child->id);
            }
            collectExpanded(*child, ids);
        }
    }
}

void ProjectTreeView::reveal(const Node& node) {
    if (const auto item = itemFor(node); item.IsOk()) {
        EnsureVisible(item); // opens the folders around it
        SelectItem(item);
    }
}

auto ProjectTreeView::iconFor(const Node& node) const -> int {
    if (&node == m_project.getRoot()) {
        return FileIcons::file("project.fbp");
    }
    if (m_missing.contains(node.id)) {
        return FileIcons::missing(node.isFolder());
    }
    return node.isFolder() ? FileIcons::folder() : FileIcons::file(node.name());
}

auto ProjectTreeView::nodeFor(const wxTreeItemId& item) const -> Node* {
    const auto it = m_itemToNode.find(item.GetID());
    return it != m_itemToNode.end() ? m_project.findNode(it->second) : nullptr;
}

auto ProjectTreeView::itemFor(const Node& node) const -> wxTreeItemId {
    const auto it = m_nodeToItem.find(node.id);
    return it != m_nodeToItem.end() ? it->second : wxTreeItemId {};
}

auto ProjectTreeView::pathOf(const Node& node) const -> wxString {
    const bool isProject = &node == m_project.getRoot() && !m_project.getProjectFile().empty();
    return toWxString(isProject ? m_project.getProjectFile() : node.path);
}

auto ProjectTreeView::mainFrame() const -> wxWindow* {
    return m_ctx.getUIManager().getMainFrame();
}

// --- context menu ----------------------------------------------------------

auto ProjectTreeView::labelFor(const Action action) const -> wxString {
    switch (action) {
    case Action::AddFolder:
        return m_ctx.tr("project.menu.addFolder");
    case Action::AddSourceFile:
        return m_ctx.tr("project.menu.addSourceFile");
    case Action::AddHeaderFile:
        return m_ctx.tr("project.menu.addHeaderFile");
    case Action::AddExisting:
        return m_ctx.tr("project.menu.addExisting");
    case Action::Rename:
        return m_ctx.tr("project.menu.rename") + "\tF2";
    case Action::Remove:
        return m_ctx.tr("project.menu.remove") + "\tDel";
    case Action::SetMainFile:
        return m_ctx.tr("project.menu.setMainFile");
    case Action::ExcludeFromBuild:
        return m_ctx.tr("project.menu.excludeFromBuild");
    case Action::Settings:
        return m_ctx.tr("project.menu.settings");
    }
    return {};
}

void ProjectTreeView::onItemActivated(wxTreeEvent& event) {
    const auto* node = nodeFor(event.GetItem());
    if (node == nullptr || node->isFolder()) {
        event.Skip(); // let folders expand / collapse
        return;
    }
    openFile(*node);
}

void ProjectTreeView::openFile(const Node& node) {
    if (std::error_code ec; std::filesystem::exists(node.path, ec)) {
        m_actions.open(pathOf(node));
        return;
    }
    updateFileStates();
    if (auto* doc = node.document(); doc->hasView()) { // its text is still there
        m_ctx.getDocumentManager().openEditorFor(*doc);
    } else {
        showProjectError("project.error.fileMissing", pathOf(node));
    }
}

void ProjectTreeView::onItemMenu(wxTreeEvent& event) {
    const auto* node = nodeFor(event.GetItem());
    if (node == nullptr) {
        return;
    }
    SelectItem(event.GetItem());

    wxMenu menu;
    const auto append = [&](const std::initializer_list<Action> group) {
        for (const auto action : group) {
            if (m_project.supports(node, action)) {
                menu.Append(menuId(action), labelFor(action));
            }
        }
    };
    if (node->isFolder()) {
        append({ Action::AddFolder, Action::AddSourceFile, Action::AddHeaderFile, Action::AddExisting });
        menu.AppendSeparator();
        m_actions.appendTerminalItem(menu);
    } else {
        m_actions.appendOpenItems(menu, pathOf(*node));
    }
    appendBuildItems(menu, *node);
    menu.AppendSeparator();
    append({ Action::Rename, Action::Remove });
    menu.AppendSeparator();
    m_actions.appendPathItems(menu, true);
    if (node == m_project.getRoot()) {
        menu.AppendSeparator();
        append({ Action::Settings });
    }
    if (m_missing.contains(node->id)) {
        disableDiskItems(menu);
    }
    PopupMenu(&menu);
}

void ProjectTreeView::appendBuildItems(wxMenu& menu, const Node& node) const {
    const bool canBeMain = m_project.supports(&node, Action::SetMainFile);
    const bool canBeExcluded = m_project.supports(&node, Action::ExcludeFromBuild);
    if (canBeMain || canBeExcluded) {
        menu.AppendSeparator();
    }
    if (canBeMain) {
        menu.AppendCheckItem(menuId(Action::SetMainFile), labelFor(Action::SetMainFile))
            ->Check(m_project.getChosenMainFile() == &node);
    }
    if (canBeExcluded) {
        auto* item = menu.AppendCheckItem(menuId(Action::ExcludeFromBuild), labelFor(Action::ExcludeFromBuild));
        item->Check(m_project.isExcluded(&node));
        item->Enable(!m_project.isExcluded(node.parent)); // else the folder has the say
    }
}

void ProjectTreeView::onMenuAction(wxCommandEvent& event) {
    auto* node = nodeFor(GetSelection());
    if (node == nullptr) {
        return;
    }
    const int id = event.GetId();
    if (id == FileActions::Open) {
        openFile(*node);
        return;
    }
    // A terminal opens in a folder, also for the root, which else is a file.
    if (!m_actions.run(id, id == FileActions::Terminal ? toWxString(node->path) : pathOf(*node))) {
        runAction(static_cast<Action>(id - kMenuActionBase), node);
    }
}

void ProjectTreeView::onCharHook(wxKeyEvent& event) {
    // While a label is edited the keys are for the text.
    const int key = event.GetKeyCode();
    auto* node = GetEditControl() != nullptr || event.HasAnyModifiers() ? nullptr : nodeFor(GetSelection());
    if (node != nullptr && key == WXK_F2) {
        runAction(Action::Rename, node);
    } else if (node != nullptr && (key == WXK_DELETE || key == WXK_NUMPAD_DELETE) && m_project.supports(node, Action::Remove)) {
        runAction(Action::Remove, node);
    } else {
        event.Skip();
    }
}

void ProjectTreeView::onStateChanged(wxTreeEvent& event) {
    event.Skip();
    m_ctx.getWorkspaceManager().scheduleProjectSave();
}

void ProjectTreeView::runAction(const Action action, Node* node) {
    switch (action) {
    case Action::AddFolder:
    case Action::AddSourceFile:
    case Action::AddHeaderFile:
        // Once the menu is gone: closing it could take the focus from the editor.
        CallAfter([this, action, id = node->id] { beginDraft(action, id); });
        break;
    case Action::AddExisting:
        addExisting();
        break;
    case Action::Rename:
        CallAfter([this, id = node->id] {
            if (const auto it = m_nodeToItem.find(id); it != m_nodeToItem.end()) {
                EditLabel(it->second);
            }
        });
        break;
    case Action::Remove:
        removeNode(node);
        break;
    case Action::SetMainFile:
        m_project.setMainFile(m_project.getChosenMainFile() == node ? nullptr : node);
        break;
    case Action::ExcludeFromBuild:
        m_project.setExcluded(node, !node->excluded);
        break;
    case Action::Settings:
        openSettings();
        break;
    }
}

void ProjectTreeView::openSettings() {
    ProjectSettingsDialog dlg(mainFrame(), m_ctx, m_project);
    dlg.create();
    dlg.ShowModal();
}

void ProjectTreeView::showProjectError(const char* key, const wxString& name) const {
    const auto message = m_ctx.tr(key);
    wxMessageBox(
        name.empty() ? message : wxString::Format(message, name),
        m_ctx.tr("project.error.title"), wxICON_ERROR | wxOK, mainFrame()
    );
}

auto ProjectTreeView::confirmAddExisting(const char* msgKey, const wxString& name) const -> bool {
    wxMessageDialog dlg(
        mainFrame(),
        wxString::Format(m_ctx.tr(msgKey), name),
        m_ctx.tr("project.exists.title"),
        wxYES_NO | wxICON_QUESTION
    );
    dlg.SetYesNoLabels(m_ctx.tr("project.exists.add"), m_ctx.tr("project.exists.cancel"));
    return dlg.ShowModal() == wxID_YES;
}

void ProjectTreeView::addExisting() {
    wxFileDialog dlg(
        mainFrame(),
        m_ctx.tr("project.addExisting.title"),
        toWxString(m_project.getRoot()->path),
        "",
        m_ctx.getConfigManager().filePatterns({ "freebasic", "all" }),
        wxFD_OPEN | wxFD_MULTIPLE | wxFD_FILE_MUST_EXIST
    );
    if (dlg.ShowModal() != wxID_OK) {
        return;
    }

    wxArrayString names;
    dlg.GetPaths(names);
    std::vector<std::filesystem::path> paths;
    for (const auto& name : names) {
        paths.push_back(toFsPath(name));
    }
    const auto result = m_project.addExisting(paths);
    m_ctx.getWorkspaceManager().claimOpenDocuments(); // some may be open already
    if (result.last != nullptr) {
        reveal(*result.last);
    }
    if (result.refused) {
        wxMessageBox(m_ctx.tr("project.error.outOfTree"), m_ctx.tr("project.error.title"), wxICON_WARNING | wxOK, mainFrame());
    }
}

void ProjectTreeView::removeNode(Node* node) {
    wxMessageDialog dlg(
        mainFrame(),
        wxString::Format(m_ctx.tr("project.remove.message"), node->name()),
        m_ctx.tr("project.remove.title"),
        wxYES_NO | wxCANCEL | wxICON_WARNING
    );
    dlg.SetExtendedMessage(deletionNote(node));
    dlg.SetYesNoCancelLabels(
        m_ctx.tr("project.remove.fromProject"),
        m_ctx.tr("project.remove.andDelete"),
        m_ctx.tr("project.remove.cancel")
    );
    const int choice = dlg.ShowModal();
    if (choice == wxID_CANCEL) {
        return;
    }
    if (choice == wxID_NO) {
        m_actions.remove(toWxString(node->path)); // also takes it out of the project
        return;
    }
    // Close any open tabs in the subtree first so the model invariant holds.
    if (closeTabs(node)) {
        m_project.removeNode(node);
    }
}

auto ProjectTreeView::deletionNote(const Node* node) const -> wxString {
    if (node->isFile()) {
        return m_ctx.tr("project.remove.deleteFile");
    }
    wxString note = m_ctx.tr("project.remove.deleteFolder");
    if (const auto others = m_project.countOtherFiles(node); others > 0) {
        note += "\n\n" + wxString::Format(m_ctx.tr("project.remove.notInProject"), static_cast<int>(others));
    }
    return note;
}

auto ProjectTreeView::closeTabs(const Node* node) -> bool {
    auto& docManager = m_ctx.getDocumentManager();
    auto docs = docManager.documentsInTabOrder();
    std::erase_if(docs, [node](const Document* doc) {
        const auto* ancestor = doc->getNode();
        while (ancestor != nullptr && ancestor != node) {
            ancestor = ancestor->parent;
        }
        return ancestor == nullptr;
    });
    return docManager.closeFiles(docs);
}

// --- inline editing --------------------------------------------------------

void ProjectTreeView::onBeginLabelEdit(wxTreeEvent& event) {
    const auto* node = nodeFor(event.GetItem());
    if (node == nullptr && (!m_draft.has_value() || m_draft->item != event.GetItem())) {
        event.Veto();
        return;
    }
    // Select the name without its extension, once the text control is there.
    const bool isFile = node != nullptr ? node->isFile() : m_draft->kind != Action::AddFolder;
    if (isFile) {
        CallAfter([this] {
            if (auto* edit = GetEditControl(); edit != nullptr) {
                if (const auto dot = edit->GetValue().rfind('.'); dot != wxString::npos && dot > 0) {
                    edit->SetSelection(0, static_cast<long>(dot));
                }
            }
        });
    }
}

void ProjectTreeView::onEndLabelEdit(wxTreeEvent& event) {
    // The changes this leads to replace items, so make them after the event.
    if (m_draft.has_value() && m_draft->item == event.GetItem()) {
        std::optional<wxString> name;
        if (!event.IsEditCancelled()) {
            name = event.GetLabel();
        }
        CallAfter([this, name] { finishDraft(name); });
    } else if (const auto* node = nodeFor(event.GetItem()); node != nullptr && !event.IsEditCancelled()) {
        CallAfter([this, id = node->id, name = event.GetLabel()] { applyRename(id, name); });
    }
}

#ifdef __WXMSW__
auto ProjectTreeView::MSWWindowProc(const WXUINT message, const WXWPARAM wParam, const WXLPARAM lParam) -> WXLRESULT {
    if (message == WM_CTLCOLOREDIT && GetEditControl() != nullptr) {
        if (auto* brush = GetEditControl()->MSWControlColor(reinterpret_cast<WXHDC>(wParam), reinterpret_cast<WXHWND>(lParam))) {
            return reinterpret_cast<WXLRESULT>(brush);
        }
    }
    return wxTreeCtrl::MSWWindowProc(message, wParam, lParam);
}
#endif

void ProjectTreeView::beginDraft(const Action kind, const Node::Id parent, wxString name) {
    discardDraft();
    const auto* folder = m_project.findNode(parent);
    if (folder == nullptr) {
        return;
    }
    const bool isFolder = kind == Action::AddFolder;
    if (name.empty()) {
        const wxString stem = isFolder ? m_actions.text("newFolderTitle", "New Folder") : wxString("untitled");
        const wxString extension = isFolder ? wxString {} : extensionFor(kind);
        name = stem + extension;
        std::error_code ec;
        for (int count = 2; std::filesystem::exists(folder->path / toFsPath(name), ec); count++) {
            name = wxString::Format("%s%d%s", stem, count, extension);
        }
    }

    // Folders come first, so start a file right after them.
    const auto& children = folder->getFolder()->children;
    const auto index = isFolder ? 0 : std::ranges::count_if(children, &Node::isFolder);
    const auto parentItem = itemFor(*folder);
    const auto icon = isFolder ? FileIcons::folder() : FileIcons::file(name);
    // Confirming a label that didn't change is reported as cancelling. Here it
    // accepts the suggested name, so let the item have another label than that.
    const auto item = InsertItem(parentItem, static_cast<std::size_t>(index), name + " ", icon);
    m_draft = Draft { .kind = kind, .parent = parent, .item = item };

    Expand(parentItem);
    SetFocus();
    SelectItem(item);
    auto* edit = EditLabel(item);
    if (edit == nullptr) {
        discardDraft();
        return;
    }
    edit->ChangeValue(name);
}

void ProjectTreeView::discardDraft() {
    if (const auto draft = std::exchange(m_draft, std::nullopt)) {
        Delete(draft->item);
    }
}

void ProjectTreeView::finishDraft(std::optional<wxString> name) {
    if (!m_draft.has_value()) {
        return;
    }
    const auto kind = m_draft->kind;
    const auto parentId = m_draft->parent;
    discardDraft();
    auto* parent = m_project.findNode(parentId);
    if (parent == nullptr) {
        return;
    }
    if (name.has_value()) {
        name->Trim().Trim(false);
    }
    if (!name.has_value() || name->empty()) {
        reveal(*parent);
        return;
    }

    const bool isFolder = kind == Action::AddFolder;
    if (!isFolder && !name->Contains(".")) {
        *name += extensionFor(kind);
    }
    if (!m_actions.checkNameValid(*name)) {
        beginDraft(kind, parentId, *name);
        return;
    }

    const auto path = parent->path / toFsPath(*name);
    auto result = isFolder ? m_project.addFolder(parent, *name) : m_project.addFile(parent, *name);
    if (!result && result.error() == Project::Error::Clash) {
        const bool inProject = std::ranges::any_of(parent->getFolder()->children, [&](const Node* node) {
            std::error_code ec; // the name may differ in case only
            return node->path == path || std::filesystem::equivalent(node->path, path, ec);
        });
        if (inProject) {
            m_actions.showError("nameExists", R"(An item named "%s" already exists.)", *name);
        }
        if (inProject || !confirmAddExisting(isFolder ? "project.exists.folder" : "project.exists.file", *name)) {
            beginDraft(kind, parentId, *name);
            return;
        }
        result = m_project.addExisting(path);
        m_ctx.getWorkspaceManager().claimOpenDocuments(); // the file may be open already
    }
    if (!result) {
        showProjectError("project.error.addFailed");
        return;
    }

    reveal(**result);
    if (auto* doc = (*result)->document(); doc != nullptr) {
        m_ctx.getDocumentManager().openEditorFor(*doc);
        if (auto* editor = doc->getEditor(); editor != nullptr) {
            editor->SetFocus();
        }
    }
}

void ProjectTreeView::applyRename(const Node::Id id, wxString name) {
    const auto* node = m_project.findNode(id);
    if (node == nullptr) {
        return;
    }
    name.Trim().Trim(false);
    if (!name.empty()) {
        if (node == m_project.getRoot()) {
            m_project.setName(name);
        } else if (name != node->name()) {
            m_actions.rename(toWxString(node->path), name);
        }
    }
    sync(); // show the name that it has now, also when the new one was refused
}

// --- drag & drop -----------------------------------------------------------

void ProjectTreeView::onBeginDrag(wxTreeEvent& event) {
    // Not allowing the event leaves the drag to us.
    const auto* node = nodeFor(event.GetItem());
    if (node == nullptr || node == m_project.getRoot() || m_drag.has_value()) {
        return; // the root cannot be moved
    }
    SetFocus(); // for Escape
    // Selected looks like marked as the target, so show the dragged item greyed.
    Unselect();
    SetItemTextColour(event.GetItem(), wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
    m_drag = Drag {
        .source = node->id,
        .target = {},
        .mouse = {},
        .hovered = {},
        .label = make_unowned<DragLabel>(this, FileIcons::images()->GetBitmap(iconFor(*node)), node->name()),
    };
    CaptureMouse();
    m_dragTimer.Start(kDragTickMs);
    updateDrag(event.GetPoint());
}

void ProjectTreeView::onMouseMove(wxMouseEvent& event) {
    if (!m_drag.has_value()) {
        event.Skip();
    } else if (event.LeftIsDown()) {
        updateDrag(event.GetPosition());
    } else {
        endDrag(); // the button was released without us noticing
    }
}

void ProjectTreeView::onLeftUp(wxMouseEvent& event) {
    if (!m_drag.has_value()) {
        event.Skip();
        return;
    }
    updateDrag(event.GetPosition());
    const auto drag = endDrag();
    auto* source = m_project.findNode(drag->source);
    auto* target = m_project.findNode(drag->target);
    if (source != nullptr && target != nullptr) {
        moveNode(source, target);
    }
}

void ProjectTreeView::onKeyDown(wxKeyEvent& event) {
    if (event.GetKeyCode() != WXK_ESCAPE || !endDrag().has_value()) {
        event.Skip();
    }
}

void ProjectTreeView::onCaptureLost(wxMouseCaptureLostEvent& /*event*/) {
    endDrag();
}

void ProjectTreeView::onDragTimer(wxTimerEvent& /*event*/) {
    if (!m_drag.has_value()) {
        return;
    }
    const auto mouse = m_drag->mouse;
    const auto margin = GetCharHeight();
    const auto height = GetClientSize().y;
    if ((mouse.y < margin && ScrollLines(-1)) || (mouse.y >= height - margin && ScrollLines(1))) {
        updateDrag(mouse); // is on another item now
    }

    m_drag->hoverTicks++;
    const auto item = m_drag->hovered;
    if (m_drag->hoverTicks == kOpenFolderTicks && item.IsOk() && ItemHasChildren(item) && !IsExpanded(item)) {
        Expand(item);
    }
}

void ProjectTreeView::updateDrag(const wxPoint& mouse) {
    const auto* source = m_project.findNode(m_drag->source);
    if (source == nullptr) {
        endDrag();
        return;
    }
    m_drag->mouse = mouse;

    int flags = 0;
    if (const auto item = HitTest(mouse, flags); item != m_drag->hovered) {
        m_drag->hovered = item;
        m_drag->hoverTicks = 0;
    }

    const auto* target = dropFolder(*source, mouse);
    if (const auto id = target != nullptr ? target->id : Node::Id {}; id != m_drag->target) {
        if (const auto* previous = m_project.findNode(m_drag->target)) {
            SetItemDropHighlight(itemFor(*previous), false);
        }
        if (target != nullptr) {
            SetItemDropHighlight(itemFor(*target), true);
        }
        m_drag->target = id;
    }
    SetCursor(target != nullptr ? wxNullCursor : wxCursor(wxCURSOR_NO_ENTRY));
    m_drag->label->setTarget(target != nullptr ? GetItemText(itemFor(*target)) : wxString {});
    m_drag->label->follow(ClientToScreen(mouse));
}

auto ProjectTreeView::endDrag() -> std::optional<Drag> {
    auto drag = std::exchange(m_drag, std::nullopt);
    if (drag.has_value()) {
        m_dragTimer.Stop();
        if (HasCapture()) {
            ReleaseMouse();
        }
        if (const auto* target = m_project.findNode(drag->target)) {
            SetItemDropHighlight(itemFor(*target), false);
        }
        if (const auto* source = m_project.findNode(drag->source)) {
            updateItem(itemFor(*source), *source); // gives it its colour back
            SelectItem(itemFor(*source));
        }
        SetCursor(wxNullCursor);
        drag->label->Destroy();
    }
    return drag;
}

auto ProjectTreeView::dropFolder(const Node& source, const wxPoint& mouse) const -> Node* {
    if (!wxRect(GetClientSize()).Contains(mouse)) {
        return nullptr;
    }
    // On a file means "into its folder", and below the last item "into the project".
    int flags = 0;
    auto* node = nodeFor(HitTest(mouse, flags));
    auto* folder = node == nullptr ? m_project.getRoot() : node->isFolder() ? node
                                                                            : node->parent;
    if (folder == source.parent) {
        return nullptr;
    }
    // A folder can't go into itself or a folder below it.
    for (const auto* cursor = folder; cursor != nullptr; cursor = cursor->parent) {
        if (cursor == &source) {
            return nullptr;
        }
    }
    return folder;
}

void ProjectTreeView::moveNode(Node* source, Node* target) {
    std::expected<void, Project::Error> result;
    m_ctx.getDocumentManager().relocate(source->path, target->path / source->path.filename(), [&] {
        result = m_project.moveNode(source, target);
        return result.has_value();
    });
    if (!result) {
        const bool clash = result.error() == Project::Error::Clash;
        showProjectError(clash ? "project.error.moveClash" : "project.error.moveFailed", source->name());
        return;
    }
    reveal(*source); // the target folder stays open
}

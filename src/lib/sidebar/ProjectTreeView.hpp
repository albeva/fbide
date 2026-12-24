//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "FileActions.hpp"
#include "workspace/Project.hpp"

namespace fbide {
class Context;
class DragLabel;
struct UsedProject;

/**
 * Sidebar tree view of the open persistent project — a thin **view** over
 * the `Project` view-model. Below it come the projects that it uses, one after
 * the other. All of them work the same way.
 *
 * It renders the node tree, raises a context menu built from what
 * `Project::supports` and the entries shared with the file browser
 * (`FileActions`), and drives the add / rename / remove / move operations: it
 * gathers user input, calls the matching `Project` method, and `sync` then
 * reflects the changed model in the tree. All tree rules and filesystem
 * side-effects live in `Project`; this class owns only the wx UI.
 *
 * Names are typed in the tree. A new file or folder starts out as a **draft**:
 * an item without a node, which goes away again when the user presses Escape.
 * Nothing is created on disk before its name is confirmed.
 *
 * Dragging is done here instead of by wxWidgets, which marks the item under the
 * mouse whether or not something can be dropped there. Here only the folder that
 * would receive the dragged item is marked, and a `DragLabel` names it.
 */
class ProjectTreeView final : public wxTreeCtrl {
public:
    NO_COPY_AND_MOVE(ProjectTreeView)
    using Node = Project::Node;

    /// Build the tree for the open project, parented to the sidebar notebook.
    ProjectTreeView(wxWindow* parent, Context& ctx);
    ~ProjectTreeView() override;

    /// Make the tree show the projects as they are now. Items that stay keep their
    /// state: expanded folders, the selection and the scroll position. Called
    /// after each change of a project.
    void sync();

    /// Capture the current expanded folders + selected node into the session of
    /// the open project.
    void captureSession();

    /// A file of the project was saved. It may have been missing until now, or
    /// include other files than before. Looks at the files once for all that are
    /// saved at the same time.
    void onFileSaved();

#ifdef __WXMSW__
protected:
    /// Give the label editor the colours of the theme. wxWidgets leaves it black
    /// on white, because it isn't one of the tree's child windows.
    auto MSWWindowProc(WXUINT message, WXWPARAM wParam, WXLPARAM lParam) -> WXLRESULT override;
#endif

private:
    using Action = Project::Action;

    /// A node by id. The project is a part of it, as two of them have the same node
    /// ids when the folder of one is a copy of the other. Finds nothing any more when
    /// the node or its project is gone.
    using Key = std::pair<Project::Id, Node::Id>;

    /// A new file or folder that the user is naming.
    struct Draft final {
        Action kind;       ///< The `Add…` action that started it.
        Key parent;        ///< Folder to create it in.
        wxTreeItemId item; ///< The item being edited.
    };

    /// A file or folder that the user is dragging.
    struct Drag final {
        Key source;               ///< The dragged node.
        Key target;               ///< Folder that receives it on a drop; invalid when none.
        wxPoint mouse;            ///< Last position of the mouse.
        wxTreeItemId hovered;     ///< Item that the mouse is on,
        int hoverTicks = 0;       ///< and for how many timer ticks.
        Unowned<DragLabel> label; ///< Follows the mouse.
    };

    /// Restore expanded folders + the selected node from the session of the open project.
    void restoreSession();

    // Items ----------------------------------------------------------------
    /// The item of `node` as the one at `index` below `parent`. `next` is the item that is
    /// there now, or invalid, and moves on. Brings all below it up to date too.
    void placeItem(const wxTreeItemId& parent, std::size_t index, wxTreeItemId& next, const Node& node);
    /// Bring the items below `item`, which shows `folder`, up to date.
    void syncChildren(const wxTreeItemId& item, const Node& folder);
    /// Show the current label, icon and font of `node` on `item`.
    void updateItem(const wxTreeItemId& item, const Node& node);
    /// The colour for the name of `node`; not a valid one for the usual colour.
    [[nodiscard]] auto colourFor(const Node& node) const -> wxColour;
    /// The colour for what is not on disk.
    [[nodiscard]] auto missingColour() const -> wxColour;
    /// Look at the disk again for what is missing, and for what is compiled.
    void readFileStates();
    /// Do that, and show what is different now.
    void updateFileStates();
    /// The user came back to FBIde, maybe after deleting or restoring files.
    void onActivateApp(wxActivateEvent& event);
    /// Delete `item` and everything below it from the tree.
    void removeItem(const wxTreeItemId& item);
    /// Forget which nodes `item` and the items below it stand for.
    void unmapItem(const wxTreeItemId& item);
    /// Append `folder` and the folders below it that are expanded to `folders`, in tree order.
    void collectExpanded(const Node& folder, std::vector<const Node*>& folders) const;
    /// Select the item of `node`, opening the folders around it.
    void reveal(const Node& node);

    [[nodiscard]] auto keyOf(const Node& node) const -> Key;
    /// The node with this key, or null.
    [[nodiscard]] auto findNode(const Key& key) const -> Node*;
    /// The project that `node` is in.
    [[nodiscard]] auto projectOf(const Node& node) const -> Project&;
    [[nodiscard]] auto iconFor(const Node& node) const -> int;
    /// The node of `item`; null for a draft, a project that can't be loaded, and an
    /// invalid item.
    [[nodiscard]] auto nodeFor(const wxTreeItemId& item) const -> Node*;
    /// The item of `node`; invalid when it has none.
    [[nodiscard]] auto itemFor(const Node& node) const -> wxTreeItemId;
    /// The path that menu entries work with: for a project its file.
    [[nodiscard]] auto pathOf(const Node& node) const -> wxString;
    /// The label for a project that can't be loaded: its path from the open project.
    [[nodiscard]] auto labelFor(const UsedProject& used) const -> wxString;
    [[nodiscard]] auto labelFor(Action action) const -> wxString;
    [[nodiscard]] auto mainFrame() const -> wxWindow*;

    // Context menu + actions ----------------------------------------------
    /// Double-click / Enter on a file node opens (or focuses) its editor.
    void onItemActivated(wxTreeEvent& event);
    /// Tell the user why the project of `item` can't be loaded.
    void showLoadProblem(const wxTreeItemId& item) const;
    /// Open the file of `node`, or tell the user that it is missing.
    void openFile(const Node& node);
    void onItemMenu(wxTreeEvent& event);
    /// Append Set as Main File and Exclude from Build, as far as they apply.
    void appendBuildItems(wxMenu& menu, const Node& node) const;
    /// The commands to build and run `project`, for the menu of its top item.
    void appendBuildCommands(wxMenu& menu, const Project& project) const;
    /// One of these was picked: the project of the selected item becomes the one to build.
    /// `CommandManager` does the rest.
    void onBuildCommand(wxCommandEvent& event);
    /// EVT_MENU_RANGE handler for the context-menu items, which act on the
    /// selected node.
    void onMenuAction(wxCommandEvent& event);
    /// F2 renames and Delete removes the selected node.
    void onCharHook(wxKeyEvent& event);
    /// A folder was opened or closed, or the selection changed.
    void onStateChanged(wxTreeEvent& event);
    void runAction(Action action, Node* node);
    void addExisting(Project& project);
    void removeNode(Node* node);
    /// What deleting `node` from disk means, to show before the user chooses.
    [[nodiscard]] auto deletionNote(const Node* node) const -> wxString;
    /// Open the (modal) project settings dialog. Root-node action.
    void openSettings(Project& project);
    /// Ask whether to add the already-existing item named `name`. `msgKey` is
    /// the localisation key for the "... already exists, add it?" message.
    [[nodiscard]] auto confirmAddExisting(const char* msgKey, const wxString& name) const -> bool;
    /// Close the tabs of the files in `node`'s subtree. Returns false, with every
    /// tab still open, if the user cancelled (caller then aborts the removal).
    [[nodiscard]] auto closeTabs(const Node* node) -> bool;
    void showProjectError(const char* key, const wxString& name = {}) const;

    // Inline editing -------------------------------------------------------
    void onBeginLabelEdit(wxTreeEvent& event);
    void onEndLabelEdit(wxTreeEvent& event);
    /// Let the user name a new file or folder in `parent`. Without a `name`, one
    /// that isn't taken is suggested.
    void beginDraft(Action kind, const Key& parent, wxString name = {});
    /// Create what the draft stands for as `name`, or nothing without a name.
    void finishDraft(std::optional<wxString> name);
    /// Remove the draft, if there is one.
    void discardDraft();
    /// Give the node with this `key` the name that was typed for it.
    void applyRename(const Key& key, wxString name);

    // Drag & drop ----------------------------------------------------------
    void onBeginDrag(wxTreeEvent& event);
    void onMouseMove(wxMouseEvent& event);
    void onLeftUp(wxMouseEvent& event);
    /// Escape cancels the drag.
    void onKeyDown(wxKeyEvent& event);
    void onCaptureLost(wxMouseCaptureLostEvent& event);
    /// While dragging: scroll when the mouse is at the top or bottom, and open
    /// a folder that it rests on.
    void onDragTimer(wxTimerEvent& event);
    /// Show what a drop at `mouse` would do.
    void updateDrag(const wxPoint& mouse);
    /// Remove everything that the drag shows. Returns the drag, if there was one.
    auto endDrag() -> std::optional<Drag>;
    /// The folder that would receive `source` when dropped at `mouse`; null when
    /// it can't be dropped there, or is in that folder already. It never leaves its project.
    [[nodiscard]] auto dropFolder(const Node& source, const wxPoint& mouse) const -> Node*;
    /// Move `source` into the folder `target`, on disk and in the project.
    void moveNode(Node* source, Node* target);

    Context& m_ctx;                                           ///< Application context.
    FileActions m_actions;                                    ///< Menu entries shared with the file browser.
    std::unordered_map<wxTreeItemId::Type, Key> m_itemToNode; ///< Tree item → node.
    std::map<Key, wxTreeItemId> m_nodeToItem;                 ///< Node → tree item.
    std::set<Key> m_missing;                                  ///< Nodes that were not on disk last time.
    std::set<Key> m_sources;                                  ///< Files with code that a build uses.
    std::set<Key> m_mainFiles;                                ///< The main file of each project that has one.
    bool m_updatePending = false;                             ///< `onFileSaved` was called, the update is to come.
    std::optional<Draft> m_draft;                             ///< New item being named, if any.
    std::optional<Drag> m_drag;                               ///< What the user is dragging, if anything.
    wxTimer m_dragTimer;                                      ///< Runs while dragging.

    wxDECLARE_EVENT_TABLE();
};

} // namespace fbide

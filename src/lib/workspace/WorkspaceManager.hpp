//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include <wx/modalhook.h>
#include "Project.hpp"

namespace fbide {
class Context;
class Document;
class EphemeralProject;
class IntellisenseService;
class NewProjectDialog;

/// A project that the open one uses, directly or through others.
struct UsedProject final {
    BuildDependency::Id id;           ///< Of the first entry in `[dependencies]` that leads to it.
    std::filesystem::path file;       ///< Its `.fbp`.
    std::unique_ptr<Project> project; ///< Null when it can't be loaded.
    wxString problem {};              ///< Why it can't be loaded, in the language of the user.
};

/**
 * Owns the open persistent project and those that it uses, the ephemeral
 * project for standalone documents, and the shared background
 * `IntellisenseService`; resolves the active project lazily from the active
 * document.
 *
 * **Destruction order:** declared after `DocumentManager` in `Context`
 * so it tears down first — the intellisense worker must stop and join
 * before the documents it may race with go away. Inside this class,
 * `m_intellisense` is the last field for the same reason.
 */
class WorkspaceManager final : private wxModalDialogHook {
public:
    NO_COPY_AND_MOVE(WorkspaceManager)

    /// Construct an empty workspace bound to the application `Context`
    /// and spin up the background intellisense worker. The worker
    /// posts results to the `DocumentManager` as its sink (already
    /// constructed by the time `Context` reaches this line).
    explicit WorkspaceManager(Context& ctx);

    /// Out-of-line so the destructor sees the full `IntellisenseService`
    /// definition when `m_intellisense` tears down (the type is only
    /// forward-declared in this header).
    ~WorkspaceManager() override;

    /// Access the shared background intellisense worker.
    [[nodiscard]] auto getIntellisense() -> IntellisenseService& { return *m_intellisense; }

    /// The single front door for opening a path. Canonicalises, then
    /// dispatches by extension:
    ///   - `.fbs` → activate a session (`DocumentManager::startSession`); returns nullptr.
    ///   - `.fbp` → load a persistent project (`loadProject`); returns nullptr.
    ///   - otherwise → an ordinary document: opens (or focuses) it. A path
    ///     that belongs to the open persistent project opens under that
    ///     project; anything else opens as a standalone document in the
    ///     shared ephemeral project.
    /// Returns the document for the ordinary case (nullptr on failure), and
    /// nullptr for the session / project dispatches. `state` is passed on to
    /// `DocumentManager::openDocument`; a project member uses what the project
    /// stores instead.
    auto openFile(const std::filesystem::path& path, const wxConfigBase* state = nullptr) -> Document*;

    /// Show the open-file dialog and route every selected path through
    /// `openFile`.
    void openFile();

    /// Open files that come from outside: the command line, another instance or the
    /// system. They wait until the main frame exists and no modal dialog is open, as
    /// opening a project closes the one that the dialog may be working with.
    void openFiles(const wxArrayString& files);

    /// Load a persistent project from a `.fbp` file. When a different
    /// project is already open, prompts the user to close it, open the new
    /// project in a separate window, or cancel. Re-opening the already-open
    /// project is a no-op that returns it. Returns the loaded project, or
    /// nullptr when it can't be loaded or the user cancels or chooses a new
    /// window; the open project stays open then.
    auto loadProject(const std::filesystem::path& projectFile) -> Project*;

    /// Let the user create a project from a template. When a project is open, they choose whether
    /// the new one is opened in place of that or is used by it. Returns the project that was opened,
    /// or nullptr; the open project stays open then.
    auto newProject() -> Project*;

    /// Let the user create a project that `user` uses, and add it to the dependencies of that.
    void addNewProject(Project& user);

    /// Let the user create a project for `user`, without changing that. Returns the `.fbp`, or
    /// `nullopt` when they cancel. `parent` is for the dialogs.
    [[nodiscard]] auto createDependency(wxWindow* parent, const Project& user) -> std::optional<std::filesystem::path>;

    /// The currently open persistent project, or nullptr when none is open.
    [[nodiscard]] auto getProject() const -> Project* { return m_project.get(); }

    /// Use `project` without a window, for a command: nothing is shown, and its session is left alone.
    void setProject(std::unique_ptr<Project> project) { m_project = std::move(project); }

    /// The project that is built and run: the open one, or the one of those it uses that the user
    /// chose instead. Null when none is open.
    [[nodiscard]] auto getProjectToBuild() const -> Project*;

    /// Choose `project`, which is one of `getProjects`. From then on it is built as if it were open
    /// itself, with its own `options.ini`. The first time it gets the target with the same name as that of the open one.
    void setProjectToBuild(Project& project);

    /// Whether the user can choose the target, compiler configuration and run parameters of `project`:
    /// for the open one, and the one to build. The others are built with those of their user.
    [[nodiscard]] auto hasOwnOptions(const Project& project) const -> bool { return &project == m_project.get() || &project == getProjectToBuild(); }

    /// The projects that the open one uses, each once: first its own `[dependencies]`, in
    /// that order, then those of each of them. They are for the tree and the editor. A
    /// build uses the copies in `Project::getDependencies`.
    [[nodiscard]] auto getUsedProjects() const -> const std::vector<UsedProject>& { return m_usedProjects; }

    /// The open project and those that it uses, as far as they are loaded. When several
    /// have the same file, it belongs to the first one.
    [[nodiscard]] auto getProjects() const -> std::vector<Project*>;

    /// The project that `node` is in.
    [[nodiscard]] auto getProjectOf(const Project::Node& node) const -> Project&;

    /// The first node with this id. The session knows nodes by their ids only, and the
    /// projects have the same ones when a project folder was copied.
    [[nodiscard]] auto findNode(Project::Node::Id id) const -> Project::Node*;

    /// The document for what the file node `file` stands for: that of the first project
    /// that has the file.
    [[nodiscard]] auto getDocumentOf(const Project::Node& file) const -> Document&;

    /// The project whose build compiles the files of `project`: the one to build, or the open one when
    /// that doesn't use `project`.
    [[nodiscard]] auto getBuildRoot(const Project& project) const -> Project&;

    /// The project with the settings to compile the files of `project` with. For one that is used
    /// by its `getBuildRoot`, that is the copy with the target and the compiler configuration of that;
    /// don't keep it. Else it is `project` itself.
    [[nodiscard]] auto getBuildProject(const ProjectBase& project) const -> const ProjectBase&;

    /// Try again to load the used projects that could not be loaded.
    void retryUsedProjects();

    /// The shared, session-long ephemeral project that owns every standalone
    /// document. Lazily created on first use (the compiler catalog isn't
    /// available at construction time) and permanent thereafter.
    [[nodiscard]] auto ephemeral() -> EphemeralProject&;

    /// Hand a freshly-created standalone document to the shared ephemeral
    /// project, which takes ownership and binds it. Returns the (non-owning)
    /// pointer for the caller's continued use.
    auto adoptStandalone(std::unique_ptr<Document> doc) -> Document*;

    /// An open document always belongs to the first project that has its file, in the
    /// order of `getProjects`: move those that don't there, keeping their tabs. Without
    /// this the same file could be open twice, with two buffers overwriting each other on
    /// save. A change of the projects calls this; call it when only the path of a document
    /// has changed. Cheap when there is nothing to move.
    void claimOpenDocuments();

    /// Make the open document `doc` of a project a standalone one. The project keeps the file.
    void releaseDocument(Document& doc);

    /// Destroy a standalone document owned by the shared ephemeral project —
    /// called when its tab closes.
    void closeStandalone(Document* doc);

    /// Every open document, across the shared ephemeral project, the open
    /// persistent project and those that it uses. Backs whole-application
    /// operations (save-all, close-all, quit, path lookup, liveness checks).
    [[nodiscard]] auto documents() const -> std::vector<Document*>;

    /// Close the persistent project and those that it uses: prompt to save each open,
    /// modified member, tear down its editors/tabs, then drop the projects (their nodes
    /// own the documents, so they are destroyed with them). Returns false — leaving the
    /// project open with all its tabs — when the user cancels a save prompt or a
    /// save fails. No-op when no project is open.
    auto closeProject() -> bool;

    /// Apply a document's saved state (scroll, caret, folds, encoding, …) from the
    /// session of the open project. No-op unless `doc` is a persistent-project member.
    /// Called by `DocumentManager` when an editor is opened.
    void applyDocumentSession(Document& doc);

    /// Capture a document's editor state into the session of the open project. No-op unless
    /// `doc` is a persistent-project member. Called when an editor closes.
    void captureDocumentSession(Document& doc);

    /// Save the encoding, line ends and type override of `doc`, which may have
    /// changed, in the `.fbp` of every project that has the file. They are project
    /// data, not part of the session. No-op for standalone documents.
    void persistProjectFile(Document& doc);

    /// Flush the open project's session (open documents, active tab, expanded
    /// folders, selected node), its `.fbp` and those of the used projects to disk.
    /// No-op when no persistent project is open. Needs the editors and tree alive.
    /// Tells the user when a `.fbp` can't be saved. Returns false when another program
    /// changed one and the user wants that version rather than the one that is open, or
    /// when that of a used project is gone.
    auto saveProjectSession() -> bool;

    /// Call `saveProjectSession` in a moment, once for a burst of changes. Called
    /// when something the session records changes. No-op while paused.
    void scheduleProjectSave();

    /// Stop or resume saving by itself. Paused while a project closes, when a
    /// save would record the documents that are already gone as not open.
    void pauseProjectSave(bool pause);

    /// Rename the file or folder at `path` to `newName`. All projects and
    /// open documents follow, also when it is a project file or a folder that
    /// contains a project. Returns false when it failed.
    auto renamePath(const std::filesystem::path& path, const wxString& newName) -> bool;

    /// Move `node` into `folder`, which is in the same project, on disk and in the
    /// project. The other projects and open documents follow.
    auto moveNode(Project::Node& node, Project::Node& folder) -> std::expected<void, Project::Error>;

    /// Delete the file or folder at `path` by calling `erase`, which returns
    /// whether it worked. If so, close its documents without asking to save them,
    /// and take it out of all projects. Returns the result of `erase`.
    auto deletePath(const std::filesystem::path& path, const std::function<bool()>& erase) -> bool;

    /// Liveness probe for a raw `ProjectBase*` held across async work.
    /// Safe to call with a stale (possibly destroyed) pointer — does
    /// not dereference `project`. Returns true when the pointer still
    /// names an owned project.
    [[nodiscard]] auto contains(const ProjectBase* project) const -> bool;

    /// What Compile and Run work with — `getProjectToBuild` while a project is open, whichever
    /// document is active. Else the shared ephemeral, or `nullptr` when no document is active.
    /// Pure query: it does not touch the ephemeral's build context — call
    /// `onActiveDocumentChanged` first to keep that in sync.
    [[nodiscard]] auto getActiveProject() const -> ProjectBase*;

    /// Single funnel for an active-document change: point the shared
    /// ephemeral's build context (sources / capabilities / compiler-config) at
    /// `doc` when it is a standalone document, else clear it. Must run before
    /// the new active document's capabilities/sources are read (e.g. before
    /// `UIManager::syncBuildCommands`).
    void onActiveDocumentChanged(Document* doc);

private:
    /// A modal dialog opens: let it.
    auto Enter(wxDialog* /*dialog*/) -> int override { return wxID_NONE; }
    /// A modal dialog was closed: open the files that came meanwhile.
    void Exit(wxDialog* dialog) override;

    /// Reopen the documents recorded in the just-loaded project's session and
    /// restore the active tab. The tree's expanded/selected state is restored
    /// by `ProjectTreeView` on construction.
    void restoreProjectSession();

    /// Read the project file at `path` without opening the project. Tells the
    /// user why when that fails, and returns null.
    [[nodiscard]] auto readProject(const std::filesystem::path& path) const -> std::unique_ptr<Project>;

    /// Create the project that the user has asked for in `dialog`, and return its `.fbp`. Tells the user when
    /// that fails.
    [[nodiscard]] auto createProject(const NewProjectDialog& dialog) const -> std::optional<std::filesystem::path>;

    /// Have `user` use the new project whose `.fbp` is `file`, and open its main file.
    void useNewProject(Project& user, const std::filesystem::path& file);

    /// Open the main file of a new project, if it has one.
    void openMainFile(const Project& project);

    /// Open `project`. Closes the one that is open without asking, so call
    /// `confirmCloseProject` for that first.
    auto installProject(std::unique_ptr<Project> project) -> Project*;

    /// The first half of `closeProject`, which the user can cancel: ask about
    /// unsaved files, and save the session.
    auto confirmCloseProject() -> bool;

    /// The second half of `closeProject`: close the tabs and drop the project.
    void dropProject();

    /// The active document may have another project now, or there is another
    /// project to build without one: bring what depends on it up to date.
    void syncActiveProject();
    /// Find out in the background what `#cmdline` in the project to build says, if that counts. The tree shows it.
    void refreshSourceOptions();

    /// Load the projects that the open one uses now and did not before, and drop those
    /// that it doesn't use any more. Open files that no project has now stay open as
    /// standalone ones.
    void updateUsedProjects();

    /// The project in `file`, for `getUsedProjects`. `user` is the `.fbp` that names it.
    [[nodiscard]] auto loadUsedProject(const std::filesystem::path& file, const std::filesystem::path& user) -> UsedProject;

    /// Make the open files of `project` standalone ones, and return them.
    auto releaseDocuments(const Project& project) -> std::vector<Document*>;

    /// `project` changed its name, tree or build settings: bring the rest up to date.
    void onProjectChanged(const Project& project);

    /// The projects may use others now, or have other files: bring the rest up to date.
    void refreshProjects();

    /// Call `change`, which changes something on disk and has all projects follow. What
    /// depends on them is brought up to date once at the end. Returns what `change` returns.
    auto withProjectsFollowing(const std::function<bool()>& change) -> bool;

    /// The delay of `scheduleProjectSave` is over.
    void onProjectSaveDue();

    /// Write the session of the open project.
    void saveSession();

    /// Whether `id` is in the session, but in no project. It may be in one that can't be loaded.
    [[nodiscard]] auto isUnknown(Project::Node::Id id) const -> bool;

    /// `ids` with the unknown ones of `previous`, each after the one that it followed there.
    [[nodiscard]] auto withUnknown(std::vector<Project::Node::Id> ids, const std::vector<Project::Node::Id>& previous) const -> std::vector<Project::Node::Id>;

    /// Save the `.fbp` of each project. Returns the ones to load again: the user wants
    /// them as they are on disk, or they are gone.
    auto saveProjectFiles() -> std::vector<const Project*>;

    /// Save the `.fbp` of `project`. See `saveProjectSession` for what happens
    /// when that fails.
    auto saveProjectFile(Project& project) -> bool;

    Context& m_ctx;
    wxArrayString m_pendingFiles;            ///< See `openFiles`.
    std::unique_ptr<Project> m_project;      ///< The open persistent project. Null when there is none.
    std::vector<UsedProject> m_usedProjects; ///< See `getUsedProjects`.
    bool m_isFollowing = false;              ///< `withProjectsFollowing` calls its function,
    bool m_hasFollowed = false;              ///< and a project has changed meanwhile.
    wxTimer m_projectSaveTimer;              ///< Delays `scheduleProjectSave`.
    bool m_projectSavePaused = false;        ///< See `pauseProjectSave`.
    /// The projects of which the user knows that the last change isn't saved. Saving is
    /// tried again and again, which must not show the same message each time.
    std::unordered_set<ProjectBase::Id> m_saveProblemsShown;
    /// The shared ephemeral project owning all standalone documents — lazily
    /// created (see `ephemeral()`), permanent once created.
    std::unique_ptr<EphemeralProject> m_ephemeral;
    /// Declared last so destruction runs first — worker thread stops
    /// and joins before the projects and documents it might race with
    /// go away.
    std::unique_ptr<IntellisenseService> m_intellisense;
};

} // namespace fbide

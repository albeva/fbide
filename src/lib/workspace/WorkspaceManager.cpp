//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "WorkspaceManager.hpp"
#include "EphemeralProject.hpp"
#include "Project.hpp"
#include "ProjectSession.hpp"
#include "analyses/intellisense/IntellisenseService.hpp"
#include "app/Context.hpp"
#include "compiler/CompilerManager.hpp"
#include "config/ConfigManager.hpp"
#include "config/FileHistory.hpp"
#include "document/Document.hpp"
#include "document/DocumentManager.hpp"
#include "document/DocumentPath.hpp"
#include "document/FileSession.hpp"
#include "sidebar/SideBarManager.hpp"
#include "ui/UIManager.hpp"

using namespace fbide;

namespace {
/// How long the project must be left alone before its session is saved.
constexpr int kProjectSaveDelayMs = 500;

/// Explain to the user why a project file could not be loaded.
auto loadErrorMessage(const Context& ctx, const ProjectFile::Error& error) -> wxString {
    const auto message = [&] -> wxString {
        switch (error.kind) {
        case ProjectFile::Error::Kind::Unreadable:
            return ctx.tr("project.error.loadFailed");
        case ProjectFile::Error::Kind::NotAProject:
            return ctx.tr("project.error.notAProject");
        case ProjectFile::Error::Kind::NewerFormat:
            return ctx.tr("project.error.newerFormat");
        case ProjectFile::Error::Kind::MergeConflict:
            return ctx.tr("project.error.mergeConflict");
        case ProjectFile::Error::Kind::InvalidEntry:
            return ctx.tr("project.error.invalidEntry");
        case ProjectFile::Error::Kind::UnknownFolder:
            return ctx.tr("project.error.unknownFolder");
        }
        return {};
    }();
    return error.where.empty() ? message : message + "\n\n" + error.where;
}

/// The project's node for the file at `path`, or null when it isn't a member.
/// Identity is on-disk sameness (see `DocumentManager::findByPath`); the exact
/// path lookup only spares the scan in the common case.
auto findMember(Project& project, const std::filesystem::path& path) -> Project::Node* {
    if (auto* node = project.findByPath(path)) {
        return node;
    }
    std::error_code ec;
    for (const auto* doc : project.getDocuments()) {
        if (std::filesystem::equivalent(doc->getFilePath(), path, ec)) {
            return doc->getNode();
        }
    }
    return nullptr;
}

/// The documents of `project` that have a tab, in the order of the tabs.
auto openMembers(const DocumentManager& docManager, const Project& project) -> std::vector<Document*> {
    auto docs = docManager.documentsInTabOrder();
    std::erase_if(docs, [&project](const Document* doc) { return doc->getProject() != &project; });
    return docs;
}
} // namespace

WorkspaceManager::WorkspaceManager(Context& ctx)
: m_ctx(ctx)
, m_intellisense(std::make_unique<IntellisenseService>(ctx, &ctx.getDocumentManager())) {
    // Saving may show a message and load the project again. The timer also fires
    // in the middle of a menu that uses the project, a pending call doesn't.
    m_projectSaveTimer.Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        m_projectSaveTimer.CallAfter([this] { onProjectSaveDue(); });
    });
}

WorkspaceManager::~WorkspaceManager() = default;

auto WorkspaceManager::openFile(const std::filesystem::path& path, const wxConfigBase* state) -> Document* {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return nullptr;
    }
    const auto canonical = canonicalizePath(path);

    // Session files activate a session, however they were opened (Open dialog,
    // recent files, browser, drop) — they are never a tab.
    if (canonical.extension() == ".fbs") {
        // startSession loads the session's documents; any previously active
        // session is saved + dropped first. Open documents stay open.
        m_ctx.getDocumentManager().startSession(toWxString(canonical));
        m_ctx.getFileHistory().addFile(canonical);
        return nullptr;
    }
    // Project files load a persistent project, not a document tab.
    if (canonical.extension() == ".fbp") {
        loadProject(canonical);
        return nullptr;
    }

    auto& docManager = m_ctx.getDocumentManager();

    // Known document — already open, or a member of the open persistent
    // project pre-created at load. Focus it, creating its editor if needed.
    if (auto* existing = docManager.findByPath(canonical)) {
        if (docManager.openEditorFor(*existing)) {
            return existing;
        }
        wxMessageBox(
            wxString::Format(m_ctx.tr("messages.loadFailed"), toWxString(canonical)),
            m_ctx.tr("project.error.title"),
            wxICON_ERROR | wxOK,
            m_ctx.getUIManager().getMainFrame()
        );
        return nullptr;
    }

    // Otherwise open it as a standalone document in the shared ephemeral.
    return docManager.openDocument(canonical, state);
}

void WorkspaceManager::openFile() {
    wxFileDialog dlg(
        m_ctx.getUIManager().getMainFrame(),
        m_ctx.tr("files.loadTitle"),
        "",
        ".bas",
        m_ctx.getConfigManager().filePatterns(
            { "fbide", "fbproject", "properties", "markdown", "batch", "bash", "makefile", "json", "css", "text", "all" }
        ),
        wxFD_FILE_MUST_EXIST | wxFD_MULTIPLE
    );
    dlg.SetFilterIndex(0); // pre-select the FBIde group (first filter) as the default

    if (dlg.ShowModal() != wxID_OK) {
        return;
    }

    wxArrayString paths;
    dlg.GetPaths(paths);
    for (const auto& path : paths) {
        openFile(toFsPath(path));
    }
}

auto WorkspaceManager::loadProject(const std::filesystem::path& projectFile) -> Project* {
    // The paths of documents are canonical too, and must be under the project.
    const auto path = canonicalizePath(projectFile);

    // Re-opening the already-open project: keep it, no prompt.
    if (m_project != nullptr && m_project->getProjectFile() == path) {
        return m_project.get();
    }

    // A different project is already open — ask what to do with it.
    if (m_project != nullptr) {
        wxMessageDialog dlg(
            m_ctx.getUIManager().getMainFrame(),
            m_ctx.tr("project.switch.message"),
            m_ctx.tr("project.switch.title"),
            wxYES_NO | wxCANCEL | wxICON_QUESTION
        );
        dlg.SetYesNoCancelLabels(
            m_ctx.tr("project.switch.close"),
            m_ctx.tr("project.switch.newWindow"),
            m_ctx.tr("project.switch.cancel")
        );
        switch (dlg.ShowModal()) {
        case wxID_YES: // Open the new project in place of the current one, below.
            break;
        case wxID_NO: { // Open the new project in a separate window (process).
            const auto exe = wxStandardPaths::Get().GetExecutablePath();
            wxExecute("\"" + exe + "\" --new-window \"" + toWxString(path) + "\"");
            return nullptr;
        }
        default: // wxID_CANCEL / dialog dismissed.
            return nullptr;
        }
    }

    // Read it first: when that fails, or the user cancels, the current project
    // stays open.
    auto loaded = readProject(path);
    if (loaded == nullptr || (m_project != nullptr && !confirmCloseProject())) {
        return nullptr;
    }
    return installProject(std::move(loaded));
}

auto WorkspaceManager::readProject(const std::filesystem::path& path) const -> std::unique_ptr<Project> {
    auto loaded = Project::loadFrom(path, m_ctx.getCompilerManager().catalog(), m_ctx.getConfigManager());
    if (!loaded) {
        wxMessageBox(
            loadErrorMessage(m_ctx, loaded.error()),
            m_ctx.tr("project.error.title"),
            wxICON_ERROR | wxOK,
            m_ctx.getUIManager().getMainFrame()
        );
        return nullptr;
    }
    return std::move(*loaded);
}

auto WorkspaceManager::installProject(std::unique_ptr<Project> project) -> Project* {
    if (m_project != nullptr) {
        dropProject();
    }
    m_project = std::move(project);
    m_project->session()->load(); // again, as closing the same project has written it
    m_project->onChange([this] { onProjectChanged(); });
    m_projectSaveProblemShown = false;

    m_ctx.getFileHistory().addFile(m_project->getProjectFile());
    m_ctx.getSideBarManager().showProjectTree(*m_project);
    m_ctx.getUIManager().syncProjectCommands();
    claimOpenDocuments(); // before the session reopens the same files
    restoreProjectSession();
    syncActiveProject(); // it may have opened no file
    return m_project.get();
}

auto WorkspaceManager::newProject() -> Project* {
    // Replacing an already-open project needs explicit confirmation.
    if (m_project != nullptr) {
        wxMessageDialog confirm(
            m_ctx.getUIManager().getMainFrame(),
            m_ctx.tr("project.new.message"),
            m_ctx.tr("project.new.title"),
            wxYES_NO | wxICON_QUESTION
        );
        if (confirm.ShowModal() != wxID_YES) {
            return nullptr;
        }
    }

    // Ask where to write the new project file.
    wxFileDialog dlg(
        m_ctx.getUIManager().getMainFrame(),
        m_ctx.tr("project.new.dialogTitle"),
        "",
        "untitled.fbp",
        m_ctx.getConfigManager().filePatterns({ "fbproject" }),
        wxFD_SAVE | wxFD_OVERWRITE_PROMPT
    );
    if (dlg.ShowModal() != wxID_OK) {
        return nullptr;
    }
    const auto projectFile = canonicalizePath(toFsPath(dlg.GetPath()));

    // Everything the user can cancel comes before the file is written, which may
    // replace that of the current project.
    if (m_project != nullptr && !confirmCloseProject()) {
        return nullptr;
    }

    // Write an empty project file, then open it like any other.
    const auto name = toWxString(projectFile.stem());
    Project draft(m_ctx.getCompilerManager().catalog(), m_ctx.getConfigManager(), name, projectFile.parent_path());
    // Its own folder for the session and options, as other projects may be in the
    // same folder. A name that can't be used for that leaves the default.
    std::ignore = draft.setSessionFile(".fbide/" + name + "/session.ini");
    draft.setBuildSettings(makeNewProjectSettings());
    if (const auto saved = draft.saveTo(projectFile); !saved) {
        wxMessageBox(
            m_ctx.tr("project.error.saveFailed"),
            m_ctx.tr("project.error.title"),
            wxICON_ERROR | wxOK,
            m_ctx.getUIManager().getMainFrame()
        );
        return nullptr;
    }
    auto created = readProject(projectFile);
    if (created == nullptr) {
        return nullptr;
    }
    auto options = created->getOptions();
    options.target = created->getBuildSettings().targets.front().id; // Debug
    created->setOptions(std::move(options));
    return installProject(std::move(created));
}

auto WorkspaceManager::ephemeral() -> EphemeralProject& {
    if (m_ephemeral == nullptr) {
        // Lazily created — the compiler catalog (owned by CompilerManager) is
        // not yet available when this WorkspaceManager is constructed.
        m_ephemeral = std::make_unique<EphemeralProject>(m_ctx.getCompilerManager().catalog());
    }
    return *m_ephemeral;
}

auto WorkspaceManager::adoptStandalone(std::unique_ptr<Document> doc) -> Document* {
    return ephemeral().adopt(std::move(doc));
}

void WorkspaceManager::claimOpenDocuments() {
    if (m_project == nullptr || m_ephemeral == nullptr) {
        return;
    }
    auto& docManager = m_ctx.getDocumentManager();
    bool claimed = false;
    for (auto* doc : m_ephemeral->getDocuments()) { // snapshot — moving a document removes it
        if (doc->isNew()) {
            continue;
        }
        auto* node = findMember(*m_project, doc->getFilePath());
        if (node == nullptr || !node->isFile() || node->document()->hasView()) {
            continue;
        }
        docManager.moveToProject(*doc, *m_project, *node);
        claimed = true;
    }
    if (!claimed) {
        return;
    }

    // No tab changed, but the active document may now have another project —
    // refresh everything that is derived from it.
    syncActiveProject();
    docManager.updateActiveTabTitle();
    docManager.refreshIntellisenseConfig();
}

void WorkspaceManager::syncActiveProject() {
    auto* active = m_ctx.getDocumentManager().getActive();
    onActiveDocumentChanged(active);
    m_ctx.getUIManager().syncBuildCommands();
    m_ctx.getCompilerManager().onActiveDocumentChanged(active);
    m_ctx.getUIManager().refreshConfigurationDisplay(); // targets or configurations
}

void WorkspaceManager::closeStandalone(Document* doc) {
    if (m_ephemeral != nullptr) {
        m_ephemeral->remove(doc);
    }
}

auto WorkspaceManager::documents() const -> std::vector<Document*> {
    std::vector<Document*> all;
    if (m_ephemeral != nullptr) {
        const auto docs = m_ephemeral->getDocuments();
        all.insert(all.end(), docs.begin(), docs.end());
    }
    if (m_project != nullptr) {
        const auto docs = m_project->getDocuments();
        all.insert(all.end(), docs.begin(), docs.end());
    }
    return all;
}

auto WorkspaceManager::closeProject() -> bool {
    if (m_project == nullptr) {
        return true;
    }
    if (!confirmCloseProject()) {
        return false;
    }
    dropProject();
    return true;
}

auto WorkspaceManager::confirmCloseProject() -> bool {
    auto& docManager = m_ctx.getDocumentManager();
    if (!docManager.confirmClose(openMembers(docManager, *m_project))) {
        return false;
    }
    // Snapshot the session (open documents, active tab, tree state) while the
    // editors and tree are still alive. When the user prefers a project file that
    // was changed on disk, closing leaves it.
    saveProjectSession();
    return true;
}

void WorkspaceManager::dropProject() {
    m_ctx.getCompilerManager().stopBuild(*m_project);
    pauseProjectSave(true); // not while only some of the documents are open
    // This keeps a persistent-project document alive (editor-less) under its node;
    // the documents are destroyed with the project below.
    auto& docManager = m_ctx.getDocumentManager();
    for (auto* document : openMembers(docManager, *m_project)) {
        docManager.discardFile(*document);
    }
    // The tree uses the project until it is hidden, so destroy the project last.
    const auto closed = std::move(m_project);
    m_ctx.getSideBarManager().hideProjectTree();
    m_ctx.getUIManager().syncProjectCommands();
    syncActiveProject();
    pauseProjectSave(false);
}

void WorkspaceManager::applyDocumentSession(Document& doc) {
    auto* node = doc.getNode();
    if (node == nullptr) {
        return; // standalone / ephemeral document — no per-project session
    }
    if (auto* session = static_cast<Project*>(doc.getProject())->session()) {
        session->applyTo(doc);
    }
}

void WorkspaceManager::captureDocumentSession(Document& doc) {
    const auto* node = doc.getNode();
    if (node == nullptr) {
        return;
    }
    if (auto* session = static_cast<Project*>(doc.getProject())->session()) {
        session->capture(doc);
    }
}

void WorkspaceManager::persistProjectFile(Document& doc) {
    if (doc.getNode() != nullptr) { // persistent-project member
        std::ignore = static_cast<Project*>(doc.getProject())->save();
        m_ctx.getSideBarManager().projectFileSaved();
        // Also saves the caret and scroll position of the document, and reports
        // when the project could not be saved.
        scheduleProjectSave();
    }
}

auto WorkspaceManager::saveProjectSession() -> bool {
    if (m_project == nullptr) {
        return true;
    }
    auto* session = m_project->session();
    if (session == nullptr) {
        return true;
    }
    const auto& docManager = m_ctx.getDocumentManager();

    // Capture every open project document (in tab order) and the active tab.
    std::vector<Project::Node::Id> openIds;
    for (auto* doc : docManager.documentsInTabOrder()) {
        if (const auto* node = doc->getNode()) {
            session->capture(*doc);
            openIds.push_back(node->id);
        }
    }
    session->setOpenDocuments(openIds);

    auto* active = docManager.getActive();
    auto* activeNode = active != nullptr ? active->getNode() : nullptr;
    session->setActiveDocument(activeNode != nullptr ? activeNode->id : Project::Node::Id {});

    // Capture the tree's expanded folders + selected node.
    m_ctx.getSideBarManager().captureProjectSession();

    session->save();
    // Opening a file may have found another encoding or other line ends than
    // the project stores.
    return saveProjectFile();
}

auto WorkspaceManager::saveProjectFile() -> bool {
    auto saved = m_project->save();
    if (saved) {
        m_projectSaveProblemShown = false;
        return true;
    }
    if (std::exchange(m_projectSaveProblemShown, true)) {
        return true;
    }

    auto* frame = m_ctx.getUIManager().getMainFrame();
    if (saved.error() == Project::Error::ChangedOnDisk) {
        wxMessageDialog dlg(
            frame,
            m_ctx.tr("project.changedOnDisk.message"),
            m_ctx.tr("project.changedOnDisk.title"),
            wxYES_NO | wxNO_DEFAULT | wxICON_EXCLAMATION
        );
        dlg.SetYesNoLabels(m_ctx.tr("project.changedOnDisk.overwrite"), m_ctx.tr("project.changedOnDisk.load"));
        if (dlg.ShowModal() != wxID_YES) {
            return false;
        }
        saved = m_project->save(Project::SaveMode::Overwrite);
    }
    if (!saved) {
        wxMessageBox(
            m_ctx.tr("project.error.saveFailed") + "\n\n" + toWxString(m_project->getProjectFile()),
            m_ctx.tr("project.error.title"),
            wxICON_ERROR | wxOK,
            frame
        );
    }
    return true;
}

void WorkspaceManager::onProjectSaveDue() {
    if (m_project == nullptr || m_projectSavePaused) {
        return;
    }
    // A dialog is open, maybe one that uses the project: wait until it is closed.
    if (!m_ctx.getUIManager().getMainFrame()->IsEnabled()) {
        scheduleProjectSave();
        return;
    }
    if (!saveProjectSession()) {
        auto loaded = readProject(m_project->getProjectFile());
        if (loaded != nullptr && confirmCloseProject()) {
            installProject(std::move(loaded));
        }
    }
}

void WorkspaceManager::scheduleProjectSave() {
    if (m_project != nullptr && !m_projectSavePaused) {
        m_projectSaveTimer.StartOnce(kProjectSaveDelayMs);
    }
}

void WorkspaceManager::pauseProjectSave(const bool pause) {
    m_projectSavePaused = pause;
    if (pause) {
        m_projectSaveTimer.Stop();
    } else {
        scheduleProjectSave();
    }
}

void WorkspaceManager::onProjectChanged() {
    m_ctx.getSideBarManager().refreshProjectTree();
    m_ctx.getUIManager().updateTitle();                     // shows the project's name
    m_ctx.getUIManager().syncBuildCommands();               // a library can't be run
    m_ctx.getDocumentManager().refreshIntellisenseConfig(); // defines and include folders
    m_projectSaveProblemShown = false;                      // this change is news to the user
    scheduleProjectSave();
}

auto WorkspaceManager::renamePath(const std::filesystem::path& path, const wxString& newName) -> bool {
    auto* node = m_project != nullptr ? findMember(*m_project, path) : nullptr;
    const auto newPath = path.parent_path() / toFsPath(newName);
    return m_ctx.getDocumentManager().relocate(path, newPath, [&] {
        if (node != nullptr && node != m_project->getRoot()) {
            return m_project->renameNode(node, newName).has_value();
        }
        std::error_code ec;
        std::filesystem::rename(path, newPath, ec);
        if (!ec && m_project != nullptr) {
            m_project->followRename(path, newPath);
        }
        return !ec;
    });
}

auto WorkspaceManager::deletePath(const std::filesystem::path& path, const std::function<bool()>& erase) -> bool {
    auto* node = m_project != nullptr ? findMember(*m_project, path) : nullptr;
    pauseProjectSave(true); // saving may load the project again, which destroys the node
    const bool erased = m_ctx.getDocumentManager().deletePath(path, erase);
    if (erased && node != nullptr && node != m_project->getRoot()) {
        m_project->removeNode(node);
    }
    pauseProjectSave(false);
    return erased;
}

void WorkspaceManager::restoreProjectSession() {
    if (m_project == nullptr) {
        return;
    }
    auto* session = m_project->session();
    if (session == nullptr) {
        return;
    }
    auto& docManager = m_ctx.getDocumentManager();
    const auto thaw = m_ctx.getUIManager().freeze();
    pauseProjectSave(true); // not while only some of the documents are open

    // Reopen the documents that were open last session, in tab order.
    for (const auto id : session->openDocuments()) {
        if (auto* node = m_project->findNode(id); node != nullptr && node->document() != nullptr) {
            docManager.openEditorFor(*node->document());
        }
    }
    // Restore the focused tab.
    if (const auto activeId = session->activeDocument()) {
        if (auto* node = m_project->findNode(activeId); node != nullptr && node->document() != nullptr && node->document()->hasView()) {
            docManager.setActive(node->document());
        }
    }
    pauseProjectSave(false);
}

auto WorkspaceManager::contains(const ProjectBase* project) const -> bool {
    // Never dereference `project`, which may already have been destroyed by the
    // time a stale pointer reaches us.
    return project != nullptr && (project == m_ephemeral.get() || project == m_project.get());
}

auto WorkspaceManager::getActiveProject() const -> ProjectBase* {
    auto* doc = m_ctx.getDocumentManager().getActive();
    return doc != nullptr ? doc->getProject() : m_project.get();
}

void WorkspaceManager::onActiveDocumentChanged(Document* doc) {
    // Keep the shared ephemeral's build context pointed at the focused
    // standalone document (drives its capabilities / sources / config); clear
    // it when the active document belongs to a persistent project or is gone.
    if (m_ephemeral != nullptr) {
        m_ephemeral->setActive(doc != nullptr && doc->getProject() == m_ephemeral.get() ? doc : nullptr);
    }
    scheduleProjectSave(); // a tab was opened, closed or selected
}

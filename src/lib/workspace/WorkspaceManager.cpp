//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "WorkspaceManager.hpp"
#include "EphemeralProject.hpp"
#include "Project.hpp"
#include "ProjectDependencies.hpp"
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
#include "workspace/settings/SettingsText.hpp"
#include "workspace/templates/NewProjectDialog.hpp"

using namespace fbide;

namespace {
/// How long the project must be left alone before its session is saved.
constexpr int kProjectSaveDelayMs = 500;

/// The project's node for the file at `path`, or null when it isn't a member.
/// Identity is on-disk sameness (see `DocumentManager::findByPath`), as the path of
/// a member may lead through a linked folder. Only files with the same name are
/// compared on disk, which is slow.
auto findMember(Project& project, const std::filesystem::path& path) -> Project::Node* {
    if (auto* node = project.findByPath(path)) {
        return node;
    }
    const auto name = path.filename().native();
    std::error_code ec;
    for (const auto* doc : project.getDocuments()) {
        const auto& member = doc->getNode()->path;
        if (member.native().ends_with(name) && std::filesystem::equivalent(member, path, ec)) {
            return doc->getNode();
        }
    }
    return nullptr;
}

/// The documents of all projects that have a tab, in the order of the tabs.
auto openMembers(const DocumentManager& docManager) -> std::vector<Document*> {
    auto docs = docManager.documentsInTabOrder();
    std::erase_if(docs, [](const Document* doc) { return doc->getNode() == nullptr; });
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
    Register(); // for `openFiles`
}

WorkspaceManager::~WorkspaceManager() = default;

void WorkspaceManager::Exit(wxDialog* /*dialog*/) {
    if (!m_pendingFiles.empty()) {
        // Later, as what has opened the dialog still works with the project.
        m_projectSaveTimer.CallAfter([this] { openFiles({}); });
    }
}

void WorkspaceManager::openFiles(const wxArrayString& files) {
    for (const auto& file : files) {
        m_pendingFiles.Add(file);
    }
    const auto* frame = m_ctx.getUIManager().getMainFrame();
    if (frame == nullptr || frame->IsBeingDeleted() || GetOpenCount() > 0) {
        return;
    }
    // Opening one may ask something, and more can come meanwhile.
    for (const auto& file : std::exchange(m_pendingFiles, {})) {
        openFile(toFsPath(file));
    }
}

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
    if (loaded != nullptr && m_project != nullptr) {
        // Closing may save this project too, if the current one uses it: read it again.
        loaded = confirmCloseProject() ? readProject(path) : nullptr;
    }
    return loaded != nullptr ? installProject(std::move(loaded)) : nullptr;
}

auto WorkspaceManager::readProject(const std::filesystem::path& path) const -> std::unique_ptr<Project> {
    auto loaded = Project::loadFrom(path, m_ctx.getCompilerManager().catalog(), m_ctx.getConfigManager());
    if (!loaded) {
        wxMessageBox(
            describeLoadError(loaded.error(), m_ctx.getConfigManager().locale()),
            m_ctx.tr("project.error.title"),
            wxICON_ERROR | wxOK,
            m_ctx.getUIManager().getMainFrame()
        );
        return nullptr;
    }
    return std::move(*loaded);
}

auto WorkspaceManager::installProject(std::unique_ptr<Project> project) -> Project* {
    // The project tree is a visible child of the sidebar before it is a page there,
    // and reads all the source files meanwhile. Without this it shows as an empty box.
    const auto thaw = m_ctx.getUIManager().freeze();

    if (m_project != nullptr) {
        dropProject();
    }
    m_project = std::move(project);
    m_project->session()->load(); // again, as closing the same project has written it
    m_project->onChange([this] { onProjectChanged(*m_project); });
    updateUsedProjects();

    m_ctx.getFileHistory().addFile(m_project->getProjectFile());
    m_ctx.getSideBarManager().showProjectTree();
    m_ctx.getUIManager().syncProjectCommands();
    restoreProjectSession();
    syncActiveProject(); // it may have opened no file
    return m_project.get();
}

auto WorkspaceManager::newProject() -> Project* {
    using Purpose = NewProjectDialog::Purpose;
    NewProjectDialog dialog(m_ctx.getUIManager().getMainFrame(), m_ctx, m_project.get(), Purpose::Open);
    dialog.create();
    // Again when something goes wrong, so that the user need not enter everything again.
    while (dialog.ShowModal() == wxID_OK) {
        // Everything that the user can cancel comes before the files are written.
        const bool isOpened = dialog.getPurpose() == Purpose::Open;
        if (isOpened && m_project != nullptr && !confirmCloseProject()) {
            continue;
        }
        const auto file = createProject(dialog);
        if (!file) {
            continue;
        }
        if (!isOpened) {
            useNewProject(*m_project, *file);
            return nullptr;
        }
        auto created = readProject(*file);
        if (created == nullptr) {
            return nullptr;
        }
        auto* project = installProject(std::move(created));
        openMainFile(*project);
        return project;
    }
    return nullptr;
}

void WorkspaceManager::addNewProject(Project& user) {
    if (const auto file = createDependency(m_ctx.getUIManager().getMainFrame(), user)) {
        useNewProject(user, *file);
    }
}

auto WorkspaceManager::createDependency(wxWindow* parent, const Project& user) -> std::optional<std::filesystem::path> {
    NewProjectDialog dialog(parent, m_ctx, &user, NewProjectDialog::Purpose::Dependency);
    dialog.create();
    while (dialog.ShowModal() == wxID_OK) {
        if (auto file = createProject(dialog)) {
            return file;
        }
    }
    return std::nullopt;
}

auto WorkspaceManager::createProject(const NewProjectDialog& dialog) const -> std::optional<std::filesystem::path> {
    const wxBusyCursor busy;
    auto file = dialog.getProject().create(m_ctx.getCompilerManager().catalog(), m_ctx.getConfigManager());
    if (file) {
        return std::move(*file);
    }
    // Files that are there already were checked by the dialog, so this is about one that has come since.
    wxMessageBox(
        wxString::Format(m_ctx.tr("project.new.failed"), toWxString(file.error().files.front())),
        m_ctx.tr("project.error.title"),
        wxICON_ERROR | wxOK,
        dialog.GetParent()
    );
    return std::nullopt;
}

void WorkspaceManager::useNewProject(Project& user, const std::filesystem::path& file) {
    auto settings = user.getBuildSettings();
    settings.addDependency(relativeFile(user.getRoot()->path, file));
    user.setBuildSettings(std::move(settings));

    const auto projects = getProjects();
    const auto found = std::ranges::find_if(projects, [&](const Project* project) { return samePath(project->getProjectFile(), canonicalizePath(file)); });
    if (found != projects.end()) {
        openMainFile(**found);
    }
}

void WorkspaceManager::openMainFile(const Project& project) {
    const auto* file = project.getChosenMainFile();
    if (file == nullptr) {
        file = project.findMainFile(project.getBuildSettings());
    }
    if (file != nullptr) {
        openFile(file->path);
    }
}

auto WorkspaceManager::getProjects() const -> std::vector<Project*> {
    std::vector<Project*> projects;
    if (m_project != nullptr) {
        projects.push_back(m_project.get());
    }
    for (const auto& used : m_usedProjects) {
        if (used.project != nullptr) {
            projects.push_back(used.project.get());
        }
    }
    return projects;
}

auto WorkspaceManager::getProjectOf(const Project::Node& node) const -> Project& {
    const auto* root = &node;
    while (root->parent != nullptr) {
        root = root->parent;
    }
    const auto projects = getProjects();
    const auto found = std::ranges::find_if(projects, [root](const Project* project) { return project->getRoot() == root; });
    assert(found != projects.end() && "the node of a project that is closed");
    return **found;
}

auto WorkspaceManager::findNode(const Project::Node::Id id) const -> Project::Node* {
    for (auto* project : getProjects()) {
        if (auto* node = project->findNode(id)) {
            return node;
        }
    }
    return nullptr;
}

auto WorkspaceManager::getDocumentOf(const Project::Node& file) const -> Document& {
    for (auto* project : getProjects()) {
        if (const auto* node = project->findByPath(file.path); node != nullptr && node->isFile()) {
            return *node->document();
        }
    }
    return *file.document();
}

auto WorkspaceManager::getProjectToBuild() const -> Project* {
    if (m_project != nullptr) {
        const auto chosen = m_project->getOptions().project;
        for (const auto& used : m_usedProjects) {
            if (used.id == chosen && used.project != nullptr) {
                return used.project.get();
            }
        }
    }
    return m_project.get();
}

void WorkspaceManager::setProjectToBuild(Project& project) {
    if (&project == getProjectToBuild()) {
        return;
    }
    const auto used = std::ranges::find_if(m_usedProjects, [&project](const UsedProject& other) { return other.project.get() == &project; });
    auto options = m_project->getOptions();
    options.project = used != m_usedProjects.end() ? used->id : BuildDependency::Id {};
    m_project->setOptions(std::move(options));

    std::error_code ec;
    if (!std::filesystem::exists(project.getStateFolder() / ProjectOptions::kFileName, ec)) {
        auto own = project.getOptions();
        own.target = project.getBuildSettings().findTargetId(m_project->getTarget().name);
        project.setOptions(std::move(own));
    }
    project.refreshDependencies();
    syncActiveProject();
    m_ctx.getDocumentManager().refreshIntellisenseConfig();
}

namespace {
/// The copy of `project` for a build of `user`. Null when that doesn't use it.
auto findCopy(const Project& user, const Project& project) -> const Project* {
    if (user.getDependencies() == nullptr) {
        return nullptr; // was loaded just now
    }
    const auto& copies = user.getDependencies()->projects;
    const auto found = std::ranges::find_if(copies, [&project](const auto& copy) { return samePath(copy->getProjectFile(), project.getProjectFile()); });
    return found != copies.end() ? found->get() : nullptr;
}
} // namespace

auto WorkspaceManager::getBuildRoot(const Project& project) const -> Project& {
    auto* chosen = getProjectToBuild();
    return &project == chosen || findCopy(*chosen, project) != nullptr ? *chosen : *m_project;
}

auto WorkspaceManager::getBuildProject(const ProjectBase& project) const -> const ProjectBase& {
    if (m_project == nullptr || project.isEphemeral()) {
        return project;
    }
    const auto& whole = static_cast<const Project&>(project);
    const auto& root = getBuildRoot(whole);
    const auto* copy = &whole != &root ? findCopy(root, whole) : nullptr;
    return copy != nullptr ? *copy : project;
}

void WorkspaceManager::updateUsedProjects() {
    auto previous = std::exchange(m_usedProjects, {});
    std::unordered_set seen { pathKey(m_project->getProjectFile()) };
    const auto addFrom = [&](const Project& user) {
        for (const auto& dependency : user.getBuildSettings().dependencies) {
            const auto file = user.getFileOf(dependency);
            if (!seen.insert(spellingKey(file)).second) {
                continue;
            }
            const auto kept = std::ranges::find_if(previous, [&file](const UsedProject& used) {
                return used.project != nullptr && samePath(used.project->getProjectFile(), file);
            });
            auto used = kept != previous.end() ? std::move(*kept) : loadUsedProject(file, user.getProjectFile());
            used.id = dependency.id;
            used.file = file;
            m_usedProjects.push_back(std::move(used));
        }
    };
    addFrom(*m_project);
    for (std::size_t index = 0; index < m_usedProjects.size(); index++) { // gets longer meanwhile
        if (const auto* project = m_usedProjects[index].project.get()) {
            addFrom(*project);
        }
    }
    for (const auto& gone : previous) {
        if (gone.project != nullptr) {
            m_ctx.getCompilerManager().stopBuild(*gone.project);
            releaseDocuments(*gone.project);
        }
    }
    getProjectToBuild()->refreshDependencies();
    claimOpenDocuments();
}

auto WorkspaceManager::loadUsedProject(const std::filesystem::path& file, const std::filesystem::path& user) -> UsedProject {
    const wxLogNull quiet;                                                     // the tree shows the problem
    auto error = ProjectFile::Error { ProjectFile::Error::Kind::NetworkPath }; // would block FBIde when it can't be reached
    if (!isNetworkPath(toWxString(file))) {
        auto loaded = Project::read(file, m_ctx.getCompilerManager().catalog(), m_ctx.getConfigManager());
        if (loaded) {
            auto& project = *loaded;
            project->loadOptions();
            project->onChange([this, changed = project.get()] { onProjectChanged(*changed); });
            return { .id = {}, .file = file, .project = std::move(project) };
        }
        error = std::move(loaded).error();
    }
    return { .id = {}, .file = file, .project = nullptr, .problem = describeProblem({ .files = { user, file }, .error = std::move(error) }, m_ctx.getConfigManager().locale()) };
}

void WorkspaceManager::releaseDocument(Document& doc) {
    adoptStandalone(static_cast<Project*>(doc.getProject())->releaseDocument(doc.getNode()));
}

auto WorkspaceManager::releaseDocuments(const Project& project) -> std::vector<Document*> {
    auto docs = m_ctx.getDocumentManager().documentsInTabOrder();
    std::erase_if(docs, [&project](const Document* doc) { return doc->getProject() != &project; });
    for (auto* doc : docs) {
        releaseDocument(*doc);
    }
    return docs;
}

void WorkspaceManager::retryUsedProjects() {
    const auto count = getProjects().size();
    if (m_isFollowing || m_project == nullptr || count == m_usedProjects.size() + 1) {
        return;
    }
    updateUsedProjects();
    if (getProjects().size() != count) {
        m_project->loadDependencies();
        refreshProjects();
    }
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
    const auto projects = getProjects();
    auto& docManager = m_ctx.getDocumentManager();
    bool claimed = false;
    for (auto* doc : docManager.documentsInTabOrder()) {
        if (doc->isNew()) {
            continue;
        }
        for (auto* project : projects) {
            if (project == doc->getProject()) {
                break; // comes before the others
            }
            const bool isStandalone = doc->getNode() == nullptr; // the paths of the others are spelled like in a project
            auto* node = isStandalone ? findMember(*project, doc->getFilePath()) : project->findByPath(doc->getFilePath());
            if (node == nullptr || !node->isFile()) {
                continue;
            }
            if (!node->document()->hasView()) {
                docManager.moveToProject(*doc, *project, *node);
                claimed = true;
            }
            break;
        }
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
    refreshSourceOptions();
}

void WorkspaceManager::refreshSourceOptions() {
    if (const auto* project = getProjectToBuild(); project != nullptr && project->getSourceOptions() != nullptr) {
        m_ctx.getCompilerManager().refreshSourceOptions(*project, [this] { m_ctx.getSideBarManager().projectFileSaved(); });
    }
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
    for (const auto* project : getProjects()) {
        const auto docs = project->getDocuments();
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
    if (!docManager.confirmClose(openMembers(docManager))) {
        return false;
    }
    // Snapshot the session (open documents, active tab, tree state) while the
    // editors and tree are still alive. When the user prefers a project file that
    // was changed on disk, closing leaves it.
    saveProjectSession();
    return true;
}

void WorkspaceManager::dropProject() {
    for (const auto* project : getProjects()) {
        m_ctx.getCompilerManager().stopBuild(*project);
    }
    pauseProjectSave(true); // not while only some of the documents are open
    // This keeps a persistent-project document alive (editor-less) under its node;
    // the documents are destroyed with the project below.
    auto& docManager = m_ctx.getDocumentManager();
    for (auto* document : openMembers(docManager)) {
        docManager.discardFile(*document);
    }
    // The compiler manager may still know a document, so destroy the projects last.
    const auto closed = std::move(m_project);
    const auto used = std::exchange(m_usedProjects, {});
    m_saveProblemsShown.clear();
    m_ctx.getSideBarManager().hideProjectTree();
    m_ctx.getUIManager().syncProjectCommands();
    syncActiveProject();
    pauseProjectSave(false);
}

void WorkspaceManager::applyDocumentSession(Document& doc) {
    // A standalone document has no per-project session.
    if (const auto* node = doc.getNode(); node != nullptr && findNode(node->id) == node) {
        m_project->session()->applyTo(doc);
    }
}

void WorkspaceManager::captureDocumentSession(Document& doc) {
    if (const auto* node = doc.getNode(); node != nullptr && findNode(node->id) == node) {
        m_project->session()->capture(doc);
    }
}

void WorkspaceManager::persistProjectFile(Document& doc) {
    if (doc.getNode() != nullptr) { // persistent-project member
        for (auto* project : getProjects()) {
            if (auto* node = project->findByPath(doc.getFilePath()); node != nullptr && node->isFile()) {
                if (!node->document()->hasView()) {
                    node->document()->copyFileOptions(doc);
                }
                std::ignore = project->save();
            }
        }
        m_ctx.getSideBarManager().projectFileSaved();
        refreshSourceOptions();
        // Also saves the caret and scroll position of the document, and reports
        // when the project could not be saved.
        scheduleProjectSave();
    }
}

auto WorkspaceManager::saveProjectSession() -> bool {
    if (m_project == nullptr) {
        return true;
    }
    saveSession();
    return saveProjectFiles().empty();
}

void WorkspaceManager::saveSession() {
    auto* session = m_project->session();
    const auto& docManager = m_ctx.getDocumentManager();
    const auto previousOpen = session->openDocuments();
    const auto previousExpanded = session->expandedFolders();

    // Capture every open project document (in tab order) and the active tab.
    std::vector<Project::Node::Id> openIds;
    for (auto* doc : docManager.documentsInTabOrder()) {
        if (const auto* node = doc->getNode(); node != nullptr && findNode(node->id) == node) {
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

    // What a used project had open comes back when the project can be loaded again.
    if (std::ranges::any_of(m_usedProjects, [](const UsedProject& used) { return used.project == nullptr; })) {
        session->setOpenDocuments(withUnknown(openIds, previousOpen));
        session->setExpandedFolders(withUnknown(session->expandedFolders(), previousExpanded));
    }

    session->save();
}

auto WorkspaceManager::isUnknown(const Project::Node::Id id) const -> bool {
    // A project that is used is expanded under the id of its dependency.
    return id && findNode(id) == nullptr && std::ranges::none_of(m_usedProjects, [id](const UsedProject& used) {
        return used.project != nullptr && used.id.value() == id.value();
    });
}

auto WorkspaceManager::withUnknown(std::vector<Project::Node::Id> ids, const std::vector<Project::Node::Id>& previous) const -> std::vector<Project::Node::Id> {
    auto place = ids.begin();
    for (const auto id : previous) {
        if (isUnknown(id)) {
            place = ids.insert(place, id);
        } else {
            const auto found = std::ranges::find(ids, id);
            if (found == ids.end()) {
                continue; // closed meanwhile
            }
            place = found;
        }
        ++place;
    }
    return ids;
}

auto WorkspaceManager::saveProjectFiles() -> std::vector<const Project*> {
    // Opening a file may have found another encoding or other line ends than
    // the project stores.
    std::vector<const Project*> outdated;
    for (auto* project : getProjects()) {
        if (!saveProjectFile(*project)) {
            outdated.push_back(project);
        }
    }
    return outdated;
}

auto WorkspaceManager::saveProjectFile(Project& project) -> bool {
    auto saved = project.save();
    if (saved) {
        m_saveProblemsShown.erase(project.getId());
        return true;
    }
    if (saved.error() == Project::Error::Missing) {
        return false; // the tree shows it
    }
    if (!m_saveProblemsShown.insert(project.getId()).second) {
        return true;
    }

    auto* frame = m_ctx.getUIManager().getMainFrame();
    if (saved.error() == Project::Error::ChangedOnDisk) {
        const bool isOpenOne = &project == m_project.get();
        wxMessageDialog dlg(
            frame,
            m_ctx.tr("project.changedOnDisk.message") + (isOpenOne ? wxString {} : "\n\n" + toWxString(project.getProjectFile())),
            m_ctx.tr("project.changedOnDisk.title"),
            wxYES_NO | wxNO_DEFAULT | wxICON_EXCLAMATION
        );
        dlg.SetYesNoLabels(m_ctx.tr("project.changedOnDisk.overwrite"), m_ctx.tr("project.changedOnDisk.load"));
        if (dlg.ShowModal() != wxID_YES) {
            return false;
        }
        saved = project.save(Project::SaveMode::Overwrite);
        if (saved && !isOpenOne) {
            m_project->loadDependencies();
            getProjectToBuild()->refreshDependencies();
            m_ctx.getDocumentManager().refreshIntellisenseConfig();
        }
    }
    if (!saved) {
        wxMessageBox(
            m_ctx.tr("project.error.saveFailed") + "\n\n" + toWxString(project.getProjectFile()),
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
    saveSession();
    const auto outdated = saveProjectFiles();
    const auto isOutdated = [&](const Project* project) { return std::ranges::find(outdated, project) != outdated.end(); };
    if (isOutdated(m_project.get())) {
        auto loaded = readProject(m_project->getProjectFile());
        if (loaded != nullptr && confirmCloseProject()) {
            installProject(std::move(loaded)); // loads the others again too
            return;
        }
    }
    bool isReplaced = false;
    for (auto& used : m_usedProjects) {
        if (used.project == nullptr || !isOutdated(used.project.get())) {
            continue;
        }
        m_ctx.getCompilerManager().stopBuild(*used.project);
        const auto docs = releaseDocuments(*used.project); // the project gets them back below
        used.project = loadUsedProject(used.file, m_project->getProjectFile()).project;
        for (auto* doc : docs) {
            const auto* node = used.project != nullptr ? used.project->findByPath(doc->getFilePath()) : nullptr;
            if (node != nullptr && node->isFile() && !doc->isModified()) {
                m_ctx.getDocumentManager().applyFileOptions(*doc, *node->document());
            }
        }
        isReplaced = true;
    }
    if (isReplaced) {
        m_project->loadDependencies();
        refreshProjects();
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

void WorkspaceManager::onProjectChanged(const Project& project) {
    m_saveProblemsShown.erase(project.getId()); // this change is news to the user
    if (m_isFollowing) {
        m_hasFollowed = true;
        return;
    }
    if (&project != m_project.get()) {
        m_project->loadDependencies(); // its copy is from the disk
    }
    refreshProjects();
}

void WorkspaceManager::refreshProjects() {
    updateUsedProjects();
    m_ctx.getSideBarManager().refreshProjectTree();
    m_ctx.getUIManager().updateTitle();                     // shows the project's name
    syncActiveProject();                                    // a library can't be run
    m_ctx.getDocumentManager().refreshIntellisenseConfig(); // defines and include folders
    scheduleProjectSave();
}

auto WorkspaceManager::withProjectsFollowing(const std::function<bool()>& change) -> bool {
    // While only some of them have followed, one that the open project uses would seem to be gone.
    m_isFollowing = true;
    const bool changed = change();
    m_isFollowing = false;
    if (std::exchange(m_hasFollowed, false)) {
        m_project->loadDependencies();
        refreshProjects();
    } else {
        claimOpenDocuments(); // one may have the path of a missing file now
    }
    return changed;
}

auto WorkspaceManager::renamePath(const std::filesystem::path& path, const wxString& newName) -> bool {
    Project::Node* node = nullptr;
    for (auto* project : getProjects()) {
        if (auto* member = findMember(*project, path); member != nullptr && member->parent != nullptr) {
            node = member;
            break;
        }
    }
    const auto oldPath = node != nullptr ? node->path : path;
    const auto newPath = path.parent_path() / toFsPath(newName);
    return withProjectsFollowing([&] {
        return m_ctx.getDocumentManager().relocate(path, newPath, [&] {
            if (node != nullptr) {
                if (!getProjectOf(*node).renameNode(node, newName)) {
                    return false;
                }
            } else {
                std::error_code ec;
                std::filesystem::rename(path, newPath, ec);
                if (ec) {
                    return false;
                }
            }
            for (auto* project : getProjects()) {
                project->followRename(oldPath, oldPath.parent_path() / toFsPath(newName));
            }
            return true;
        });
    });
}

auto WorkspaceManager::moveNode(Project::Node& node, Project::Node& folder) -> std::expected<void, Project::Error> {
    const auto oldPath = node.path;
    const auto newPath = folder.path / oldPath.filename();
    std::expected<void, Project::Error> result;
    withProjectsFollowing([&] {
        return m_ctx.getDocumentManager().relocate(oldPath, newPath, [&] {
            result = getProjectOf(node).moveNode(&node, &folder);
            if (result) {
                for (auto* project : getProjects()) {
                    project->followRename(oldPath, newPath);
                }
            }
            return result.has_value();
        });
    });
    return result;
}

auto WorkspaceManager::deletePath(const std::filesystem::path& path, const std::function<bool()>& erase) -> bool {
    std::vector<std::pair<Project*, Project::Node*>> members;
    for (auto* project : getProjects()) {
        members.emplace_back(project, findMember(*project, path)); // before the file is gone
    }
    pauseProjectSave(true); // saving may load a project again, which destroys the nodes
    const bool erased = withProjectsFollowing([&] {
        if (!m_ctx.getDocumentManager().deletePath(path, erase)) {
            return false;
        }
        for (const auto& [project, node] : members) {
            const auto& file = project->getProjectFile();
            if (project != m_project.get() && (samePath(file, path) || underPath(file, path))) {
                continue; // it is gone itself, and saving would create its file again
            }
            if (node != nullptr && node->parent != nullptr) {
                project->removeNode(node);
            }
            project->followDeletion(path);
        }
        return true;
    });
    pauseProjectSave(false);
    return erased;
}

void WorkspaceManager::restoreProjectSession() {
    const auto* session = m_project->session();
    auto& docManager = m_ctx.getDocumentManager();
    pauseProjectSave(true); // not while only some of the documents are open

    // Reopen the documents that were open last session, in tab order.
    for (const auto id : session->openDocuments()) {
        if (const auto* node = findNode(id); node != nullptr && node->isFile()) {
            docManager.openEditorFor(getDocumentOf(*node));
        }
    }
    // Restore the focused tab.
    if (const auto* node = findNode(session->activeDocument()); node != nullptr && node->isFile()) {
        if (auto& doc = getDocumentOf(*node); doc.hasView()) {
            docManager.setActive(&doc);
        }
    }
    pauseProjectSave(false);
}

auto WorkspaceManager::contains(const ProjectBase* project) const -> bool {
    // Never dereference `project`, which may already have been destroyed by the
    // time a stale pointer reaches us.
    return project != nullptr
        && (project == m_ephemeral.get() || project == m_project.get() || std::ranges::any_of(m_usedProjects, [project](const UsedProject& used) {
               return used.project.get() == project;
           }));
}

auto WorkspaceManager::getActiveProject() const -> ProjectBase* {
    if (auto* project = getProjectToBuild(); project != nullptr) {
        return project;
    }
    const auto* doc = m_ctx.getDocumentManager().getActive();
    return doc != nullptr ? doc->getProject() : nullptr;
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

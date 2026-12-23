//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "Project.hpp"
#include "ProjectSession.hpp"
#include "config/ConfigManager.hpp"
#include "document/Document.hpp"
#include "document/DocumentPath.hpp"
#include "document/DocumentType.hpp"
#include "utils/PathConversions.hpp"

using namespace fbide;
namespace fs = std::filesystem;

namespace {

// Ordering for a folder's children: folders before files, then
// case-insensitive by filename. Names differing only by case still get a fixed
// order, so the project file doesn't change between saves.
auto nameLess(const Project::Node* lhs, const Project::Node* rhs) -> bool {
    if (lhs->isFolder() != rhs->isFolder()) {
        return lhs->isFolder(); // folders before files
    }
    const auto order = lhs->name().CmpNoCase(rhs->name());
    return order != 0 ? order < 0 : lhs->name() < rhs->name();
}

// Validate that no file in the subtree still has an open editor/tab — its
// EditorPanel back-links the Document we're about to destroy, so callers must
// close the relevant tabs through DocumentManager first.
void assertNoOpenEditor(const Project::Node* node) {
    if (const auto* file = node->getFile()) {
        assert((file->doc == nullptr || !file->doc->hasView()) && "removeNode: file is open — close its tab first");
        return;
    }
    for (const auto* child : node->getFolder()->children) {
        assertNoOpenEditor(child);
    }
}

// Add everything in `folder` to `ids`.
void collectContents(const Project::Node& folder, std::unordered_set<Project::Node::Id>& ids) {
    for (const auto* child : folder.getFolder()->children) {
        ids.insert(child->id);
        if (child->isFolder()) {
            collectContents(*child, ids);
        }
    }
}

// Add what is in `folder` but not on disk to `ids`.
void collectMissing(const Project::Node& folder, std::unordered_set<Project::Node::Id>& ids) {
    std::error_code ec;
    fs::directory_iterator it(folder.path, ec);
    if (ec && !fs::is_directory(folder.path, ec)) {
        collectContents(folder, ids);
        return;
    }
    // Listing the folder is much faster than asking about each file in it.
    std::unordered_map<wxString, const Project::Node*> unseen;
    for (const auto* child : folder.getFolder()->children) {
        unseen.emplace(spellingKey(child->path.filename()), child);
    }
    for (const fs::directory_iterator end; it != end && !unseen.empty(); it.increment(ec)) {
        const auto found = unseen.find(spellingKey(it->path().filename()));
        if (std::error_code typeError; found != unseen.end() && it->is_directory(typeError) == found->second->isFolder()) {
            unseen.erase(found);
        }
    }
    // The system may still know the others by another spelling of the name.
    for (const auto* child : unseen | std::views::values) {
        const auto status = fs::status(child->path, ec);
        if (!fs::exists(status) || fs::is_directory(status) != child->isFolder()) {
            ids.insert(child->id);
        }
    }
    for (const auto* child : folder.getFolder()->children) {
        if (child->isFolder()) {
            collectMissing(*child, ids);
        }
    }
}

} // namespace

Project::Project(CompilerConfigCatalog& catalog, ConfigManager& config, wxString name, fs::path rootDir)
: ProjectBase(catalog)
, m_config(config)
, m_name(std::move(name)) {
    createRoot(std::move(rootDir));
}

Project::~Project() = default;

void Project::setName(wxString name) {
    if (name != m_name) {
        m_name = std::move(name);
        changed();
    }
}

auto Project::getSessionPath() const -> fs::path {
    return (m_root->path / toFsPath(m_sessionFile)).lexically_normal();
}

auto Project::setSessionFile(const wxString& file) -> bool {
    if (file.find_first_of("\\\"\r\n\t") != wxString::npos) {
        return false; // an INI file escapes these, and other tools don't expect that
    }
    const auto path = toFsPath(file).lexically_normal();
    if (path.has_root_path() || !path.has_filename() || path == "." || !isUnderRoot(m_root->path / path)) {
        return false;
    }
    m_sessionFile = file;
    return true;
}

auto Project::makeDocument(const fs::path& path) const -> std::unique_ptr<Document> {
    return std::make_unique<Document>(m_config, m_config.documentTypeForPath(path), nullptr);
}

auto Project::makeNodeId() const -> Node::Id {
    // Random ids practically never collide, but guarantee uniqueness within the
    // project by re-rolling on the rare clash with an existing node.
    auto id = Node::Id::generate();
    while (m_nodes.contains(id)) {
        id = Node::Id::generate();
    }
    return id;
}

auto Project::isValidName(const wxString& name) -> bool {
    if (name.empty() || name == "." || name == ".." || name.Contains("/") || name.Contains("\\")) {
        return false;
    }
    return !toFsPath(name).has_root_name(); // "C:x" would replace the parent path
}

void Project::createRoot(fs::path rootDir) {
    const auto id = makeNodeId();
    auto root = std::make_unique<Node>(Node {
        .id = id,
        .parent = nullptr,
        .path = std::move(rootDir),
        .entry = Node::Folder {},
    });
    m_root = m_nodes.emplace(id, std::move(root)).first->second.get();
    if (!m_root->path.empty()) {
        m_pathMap.emplace(spellingKey(m_root->path), m_root);
    }
}

auto Project::attachNode(Node* parent, fs::path path, Node::Entry entry) -> Node* {
    return attachNode(parent, makeNodeId(), std::move(path), std::move(entry));
}

auto Project::attachNode(Node* parent, const Node::Id id, fs::path path, Node::Entry entry) -> Node* {
    auto node = std::make_unique<Node>(Node {
        .id = id,
        .parent = parent,
        .path = std::move(path),
        .entry = std::move(entry),
    });
    auto* ptr = node.get();
    m_nodes.emplace(ptr->id, std::move(node));
    if (!ptr->path.empty()) {
        m_pathMap.emplace(spellingKey(ptr->path), ptr);
    }
    // A file node owns an editor-less document, bound to the node.
    if (auto* file = ptr->getFile()) {
        file->doc = makeDocument(ptr->path);
        file->doc->bindToProject(this, ptr);
    }
    insertChild(parent, ptr);
    return ptr;
}

void Project::insertChild(Node* folder, Node* child) {
    auto& [sort, children] = *folder->getFolder();
    switch (sort) {
    case Node::SortOrder::Name:
        children.insert(std::ranges::upper_bound(children, child, nameLess), child);
        break;
    }
}

auto Project::addFolder(Node* parent, const wxString& name) -> std::expected<Node*, Error> {
    if (parent == nullptr) {
        parent = m_root;
    }
    assert(parent->isFolder() && "parent must be a folder");
    if (!isValidName(name)) {
        return std::unexpected(Error::InvalidName);
    }

    const auto path = parent->path / toFsPath(name);
    if (isTaken(path)) {
        return std::unexpected(Error::Clash);
    }
    std::error_code ec;
    fs::create_directory(path, ec);
    if (ec) {
        return std::unexpected(Error::IoError);
    }

    auto* node = attachNode(parent, path, Node::Folder {});
    changed();
    return node;
}

auto Project::addFile(Node* parent, const wxString& name) -> std::expected<Node*, Error> {
    if (parent == nullptr) {
        parent = m_root;
    }
    assert(parent->isFolder() && "parent must be a folder");
    if (!isValidName(name)) {
        return std::unexpected(Error::InvalidName);
    }

    const auto path = parent->path / toFsPath(name);
    if (isTaken(path)) {
        return std::unexpected(Error::Clash);
    }
    {
        std::ofstream out(path);
        if (!out) {
            return std::unexpected(Error::IoError);
        }
    }

    auto* node = attachNode(parent, path, Node::File {});
    changed();
    return node;
}

auto Project::ensureFolderChain(const fs::path& dir) -> std::expected<Node*, Error> {
    if (samePath(dir, m_root->path)) {
        return m_root;
    }
    if (!isUnderRoot(dir)) {
        return std::unexpected(Error::OutOfTree);
    }
    if (auto* node = findByPath(dir)) {
        if (!node->isFolder()) {
            return std::unexpected(Error::Clash);
        }
        return node;
    }

    auto parent = ensureFolderChain(dir.parent_path());
    if (!parent) {
        return std::unexpected(parent.error());
    }
    return attachNode(*parent, (*parent)->path / dir.filename(), Node::Folder {});
}

auto Project::addExisting(const fs::path& path) -> std::expected<Node*, Error> {
    const auto count = m_nodes.size();
    auto node = attachExisting(path);
    if (m_nodes.size() != count) {
        changed();
    }
    return node;
}

auto Project::addExisting(const std::vector<fs::path>& paths) -> AddResult {
    AddResult result;
    const auto count = m_nodes.size();
    for (const auto& path : paths) {
        if (const auto node = attachExisting(path)) {
            result.last = *node;
        } else {
            result.refused = true;
        }
    }
    if (m_nodes.size() != count) {
        changed();
    }
    return result;
}

auto Project::attachExisting(const fs::path& existing) -> std::expected<Node*, Error> {
    // Use the names on disk: another system may tell "Main.bas" and "main.bas"
    // apart. A link in the project that leads out of it is used as it is.
    auto path = canonicalizePath(existing);
    if (!isUnderRoot(path)) {
        path = existing.lexically_normal();
        if (!isUnderRoot(path)) {
            return std::unexpected(Error::OutOfTree);
        }
    }
    if (auto* node = findByPath(path)) {
        return node; // already part of the project
    }

    std::error_code ec;
    const bool isDir = fs::is_directory(path, ec);
    auto parent = ensureFolderChain(path.parent_path());
    if (!parent) {
        return std::unexpected(parent.error());
    }
    return attachNode(
        *parent, (*parent)->path / path.filename(),
        isDir ? Node::Entry { Node::Folder {} } : Node::Entry { Node::File {} }
    );
}

void Project::removeNode(Node* node) {
    assert(node != nullptr);
    assert(node != m_root && "cannot remove the project root");
    assertNoOpenEditor(node);
    detachNode(node);
    changed();
}

auto Project::countOtherFiles(const Node* node) const -> std::size_t {
    assert(node != nullptr && node->isFolder());
    std::error_code ec;
    std::size_t onDisk = 0;
    for (fs::recursive_directory_iterator it(node->path, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
        std::error_code statusError;
        if (!fs::is_directory(it->symlink_status(statusError))) {
            onDisk++;
        }
    }
    // By key, as two entries of the project may mean the same file.
    std::unordered_set<wxString> members;
    for (const auto* doc : getDocuments()) {
        const auto& path = doc->getFilePath();
        if (std::error_code existsError; underPath(path, node->path) && fs::exists(path, existsError)) {
            members.insert(pathKey(path));
        }
    }
    return onDisk - std::min(onDisk, members.size());
}

auto Project::findMissing() const -> std::unordered_set<Node::Id> {
    std::unordered_set<Node::Id> ids;
    collectMissing(*m_root, ids);
    return ids;
}

auto Project::moveNode(Node* node, Node* newParent) -> std::expected<void, Error> {
    assert(node != nullptr);
    assert(node != m_root && "cannot move the project root");
    assert(newParent != nullptr);
    assert(newParent->isFolder() && "newParent must be a folder");

    // Cycle prevention: walking newParent's ancestry must never reach node.
    for (const auto* cursor = newParent; cursor != nullptr; cursor = cursor->parent) {
        assert(cursor != node && "moveNode would create a cycle");
    }

    if (node->parent == newParent) {
        return {}; // already there
    }

    const auto newPath = newParent->path / node->path.filename();
    if (isTaken(newPath, node)) {
        return std::unexpected(Error::Clash);
    }
    std::error_code ec;
    fs::rename(node->path, newPath, ec);
    if (ec) {
        return std::unexpected(Error::IoError);
    }

    relocate(node, newParent, newPath);
    changed();
    return {};
}

auto Project::renameNode(Node* node, const wxString& newName) -> std::expected<void, Error> {
    assert(node != nullptr);
    assert(node != m_root && "cannot rename the project root");
    if (!isValidName(newName)) {
        return std::unexpected(Error::InvalidName);
    }

    const auto newPath = node->path.parent_path() / toFsPath(newName);
    if (newPath == node->path) {
        return {};
    }
    if (isTaken(newPath, node)) {
        return std::unexpected(Error::Clash);
    }
    std::error_code ec;
    fs::rename(node->path, newPath, ec);
    if (ec) {
        return std::unexpected(Error::IoError);
    }

    relocate(node, node->parent, newPath);
    changed();
    return {};
}

void Project::followRename(const fs::path& from, const fs::path& to) {
    const auto projectFile = rebasePath(m_projectFile, from, to);
    if (!projectFile) {
        return; // the project file is in the root, so that didn't move either
    }
    m_projectFile = *projectFile;
    if (const auto root = rebasePath(m_root->path, from, to)) {
        setNodePath(m_root, *root);
        m_session->setPath(getSessionPath());
    }
    changed();
}

auto Project::findNode(const Node::Id id) -> Node* {
    const auto it = m_nodes.find(id);
    return it != m_nodes.end() ? it->second.get() : nullptr;
}

auto Project::findNode(const Node::Id id) const -> const Node* {
    const auto it = m_nodes.find(id);
    return it != m_nodes.end() ? it->second.get() : nullptr;
}

auto Project::findByPath(const fs::path& path) -> Node* {
    const auto it = m_pathMap.find(spellingKey(path));
    return it != m_pathMap.end() ? it->second : nullptr;
}

auto Project::setFilePath(Node* file, const fs::path& newPath) -> std::expected<void, Error> {
    assert(file != nullptr);
    assert(file->isFile() && "setFilePath is file-only; use renameNode for folders");
    const auto parent = ensureFolderChain(newPath.parent_path());
    if (!parent) {
        return std::unexpected(parent.error());
    }
    if (auto* replaced = findByPath(newPath); replaced != nullptr && replaced != file) {
        if (replaced->isFolder()) {
            return std::unexpected(Error::Clash);
        }
        assertNoOpenEditor(replaced);
        detachNode(replaced);
    }
    relocate(file, *parent, (*parent)->path / newPath.filename());
    changed();
    return {};
}

void Project::adoptDocument(Node* file, std::unique_ptr<Document> doc) {
    assert(file != nullptr && file->isFile());
    assert(doc != nullptr);
    auto& slot = file->getFile()->doc;
    assert((slot == nullptr || !slot->hasView()) && "adoptDocument: file is already open in the project");

    const auto previous = std::exchange(slot, std::move(doc));
    slot->bindToProject(this, file);
    fileOptionsChanged();
    // Encoding and EOL belong to the text that `doc` holds, so they stay.
    if (previous != nullptr && previous->isTypeOverridden() && !slot->isTypeOverridden()) {
        slot->setType(previous->getType());
    }
}

void Project::setNodePath(Node* node, const fs::path& newPath) {
    assert(node != nullptr);
    if (!node->path.empty()) {
        m_pathMap.erase(spellingKey(node->path));
    }
    node->path = newPath;
    if (!newPath.empty()) {
        [[maybe_unused]] const auto added = m_pathMap.emplace(spellingKey(newPath), node).second;
        assert(added && "duplicate path in project node index");
    }
    if (const auto* folder = node->getFolder()) {
        for (auto* child : folder->children) {
            setNodePath(child, newPath / child->path.filename());
        }
    } else if (auto* doc = node->document()) {
        doc->onPathChanged();
    }
}

auto Project::isTaken(const fs::path& path, const Node* self) const -> bool {
    // A member may be missing on disk.
    if (const auto it = m_pathMap.find(spellingKey(path)); it != m_pathMap.end() && it->second != self) {
        return true;
    }
    // Where case doesn't matter, "a.bas" is found under its new name "A.bas".
    std::error_code ec;
    return fs::exists(path, ec) && (self == nullptr || !fs::equivalent(path, self->path, ec));
}

void Project::relocate(Node* node, Node* newParent, const fs::path& newPath) {
    std::erase(node->parent->getFolder()->children, node);
    setNodePath(node, newPath);
    node->parent = newParent;
    insertChild(newParent, node); // the name may have changed
}

void Project::detachNode(Node* node) {
    std::erase(node->parent->getFolder()->children, node);
    destroySubtree(node);
}

void Project::destroySubtree(Node* node) {
    assert(node != nullptr);
    if (const auto* folder = node->getFolder()) {
        for (auto* child : folder->children) {
            destroySubtree(child);
        }
    }
    // Prune the removed node from the session (per-doc state + tree state) so it
    // doesn't linger in `.fbide/session.ini`.
    if (m_session != nullptr) {
        m_session->forget(node->id);
    }
    if (!node->path.empty()) {
        m_pathMap.erase(spellingKey(node->path));
    }
    m_nodes.erase(node->id);
}

auto Project::contextActions(const Node* node) const -> std::vector<Action> {
    assert(node != nullptr);
    if (node->isFolder()) {
        std::vector<Action> actions {
            Action::AddFolder,
            Action::AddSourceFile,
            Action::AddHeaderFile,
            Action::AddExisting,
            Action::Rename,
        };
        // The root has project settings, and can't be removed.
        actions.push_back(node == m_root ? Action::Settings : Action::Remove);
        return actions;
    }
    return { Action::Rename, Action::Remove };
}

auto Project::isUnderRoot(const fs::path& candidate) const -> bool {
    if (candidate.empty() || m_root->path.empty()) {
        return true;
    }
    // Lexical comparison only — symlink resolution would require a
    // canonicalisation step that can fail on paths that don't exist yet.
    const auto path = candidate.lexically_normal();
    return samePath(path, m_root->path) || underPath(path, m_root->path);
}

auto Project::getDocuments() const -> std::vector<Document*> {
    std::vector<Document*> result;
    result.reserve(m_nodes.size());
    for (const auto& nodePtr : m_nodes | std::views::values) {
        if (const auto* file = nodePtr->getFile(); file != nullptr && file->doc != nullptr) {
            result.push_back(file->doc.get());
        }
    }
    return result;
}

auto Project::getSources() const -> std::vector<Document*> {
    std::vector<Document*> result;
    for (const auto& node : m_nodes | std::views::values) {
        if (const auto* file = node->getFile(); file != nullptr && file->doc != nullptr) {
            if (toWxString(node->path.extension()).IsSameAs(".bas", false)) {
                result.push_back(file->doc.get());
            }
        }
    }
    return result;
}

// --- Persistence -----------------------------------------------------------

auto Project::saveTo(const fs::path& projectFile) const -> std::expected<void, Error> {
    if (!ProjectFile::write(projectFile, ProjectFile::format(*this))) {
        return std::unexpected(Error::IoError);
    }
    return {};
}

auto Project::loadFrom(const fs::path& projectFile, CompilerConfigCatalog& catalog, ConfigManager& config)
    -> std::expected<std::unique_ptr<Project>, ProjectFile::Error> {
    auto project = std::make_unique<Project>(catalog, config, toWxString(projectFile.stem()), projectFile.parent_path());
    auto text = ProjectFile::read(projectFile, *project);
    if (!text) {
        return std::unexpected(std::move(text).error());
    }
    project->m_projectFile = projectFile;
    project->m_fileText = std::move(*text);
    project->m_savedText = ProjectFile::format(*project);
    project->m_unsaved = false;
    project->m_session = std::make_unique<ProjectSession>(project->getSessionPath());
    project->m_session->load();
    return project;
}

auto Project::save(const SaveMode mode) -> std::expected<void, Error> {
    if (m_projectFile.empty() || !m_unsaved) {
        return {};
    }
    auto text = ProjectFile::format(*this);
    if (text == m_savedText) {
        m_unsaved = false;
        return {};
    }
    // The file is written as a whole, which would drop what someone else added,
    // for example by updating from version control. A file that is gone has
    // nothing to lose.
    if (std::error_code ec; mode == SaveMode::KeepOther && fs::exists(m_projectFile, ec)) {
        const auto onDisk = ProjectFile::readText(m_projectFile);
        if (!onDisk) {
            return std::unexpected(Error::IoError);
        }
        if (*onDisk != m_fileText) {
            return std::unexpected(Error::ChangedOnDisk);
        }
    }
    if (!ProjectFile::write(m_projectFile, text)) {
        wxLogError("Failed to save project file '%s'", toWxString(m_projectFile));
        return std::unexpected(Error::IoError);
    }
    m_fileText = text;
    m_savedText = std::move(text);
    m_unsaved = false;
    return {};
}

void Project::changed() {
    m_unsaved = true;
    std::ignore = save(); // the listener has it saved again, and reports a failure
    if (m_listener) {
        m_listener();
    }
}

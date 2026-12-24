//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "Project.hpp"
#include "ProjectDependencies.hpp"
#include "ProjectSession.hpp"
#include "analyses/lexer/MemoryDocument.hpp"
#include "analyses/lexer/StyleLexer.hpp"
#include "analyses/lexer/StyledSource.hpp"
#include "analyses/symbols/SymbolTable.hpp"
#include "compiler/CompileCommand.hpp"
#include "compiler/CompilerConfigCatalog.hpp"
#include "config/ConfigManager.hpp"
#include "document/Document.hpp"
#include "document/DocumentIO.hpp"
#include "document/DocumentPath.hpp"
#include "document/DocumentType.hpp"
#include "editor/lexilla/FBSciLexer.hpp"
#include "settings/SettingsText.hpp"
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

// Add the files below `folder` that may hold code, in the order of the tree.
void collectSources(const Project::Node& folder, std::vector<const Project::Node*>& files) {
    for (const auto* child : folder.getFolder()->children) {
        if (child->isFolder()) {
            collectSources(*child, files);
        } else if (Project::isSource(*child) || child->document()->getType() == DocumentType::FreeBASIC) {
            files.push_back(child);
        }
    }
}

void collectResources(const Project::Node& folder, std::vector<const Project::Node*>& files) {
    if (folder.excluded) {
        return;
    }
    for (const auto* child : folder.getFolder()->children) {
        if (child->isFolder()) {
            collectResources(*child, files);
        } else if (Project::isResource(*child) && !child->excluded) {
            files.push_back(child);
        }
    }
}

// What a file has that matters to a build.
struct Scan final {
    std::vector<wxString> includes {}; ///< The targets of the `#include`s.
    bool hasCmdline = false;           ///< See `mentionsCmdline`.
};

// Read the file of `doc`; null when that can't be done.
auto scanSource(const Document& doc) -> std::optional<Scan> {
    const wxLogNull quiet; // the compiler reports files that can't be read
    const auto loaded = DocumentIO::load(doc.getFilePath(), doc.getEncoding(), doc.getEolMode());
    if (!loaded) {
        return std::nullopt;
    }
    // Most includes are near the top. What comes after the last one doesn't matter,
    // and lexing it takes most of the time.
    constexpr std::string_view include = "include";
    auto source = loaded->text.utf8_string();
    const bool hasCmdline = mentionsCmdline(source);
    const auto last = std::ranges::find_end(source, include, [](const char lhs, const char rhs) { return (lhs | 0x20) == rhs; });
    if (last.empty()) {
        return Scan { .hasCmdline = hasCmdline };
    }
    const auto name = std::ranges::find(last.end(), source.end(), '"'); // may be on one of the next lines
    source.erase(std::ranges::find(name, source.end(), '\n'), source.end());
    source += '\n'; // the lexer needs it to finish the last line

    MemoryDocument text;
    text.Set(std::move(source));
    auto* fb = FBSciLexer::Create();
    fb->Lex(0, text.Length(), +ThemeCategory::Default, &text);
    fb->Release();
    lexer::MemoryDocStyledSource styled(text);
    return Scan { .includes = findIncludes(lexer::StyleLexer(styled).tokenise()), .hasCmdline = hasCmdline };
}

// For each file the ones it includes, or the ones that include it.
using FileLinks = std::unordered_map<const Project::Node*, std::vector<const Project::Node*>>;

// All files that `links` lead to from `start`. That has `start` itself only when
// files include each other.
auto followLinks(const FileLinks& links, const Project::Node* start) -> std::unordered_set<const Project::Node*> {
    std::unordered_set<const Project::Node*> found;
    std::vector pending { start };
    while (!pending.empty()) {
        const auto it = links.find(pending.back());
        pending.pop_back();
        if (it == links.end()) {
            continue;
        }
        for (const auto* file : it->second) {
            if (found.insert(file).second) {
                pending.push_back(file);
            }
        }
    }
    return found;
}

// The one of `modules` that is the main file without the user choosing it.
auto obviousMainFile(const std::vector<const Project::Node*>& modules, const fs::path& root) -> const Project::Node* {
    if (modules.size() == 1) {
        return modules.front();
    }
    const auto found = std::ranges::find_if(modules, [&root](const Project::Node* file) {
        return samePath(file->path, root / "main.bas");
    });
    return found != modules.end() ? *found : nullptr;
}

// The file name of an output for a system of `family`.
auto outputFileName(const wxString& name, const BuildSettings::OutputType type, const FbcSystem::Family family) -> wxString {
    switch (type) {
    case BuildSettings::OutputType::Executable:
        return family == FbcSystem::Family::Windows || family == FbcSystem::Family::Dos ? name + ".exe" : name;
    case BuildSettings::OutputType::StaticLibrary:
        return "lib" + name + ".a";
    case BuildSettings::OutputType::DynamicLibrary:
        switch (family) {
        case FbcSystem::Family::Windows:
            return name + ".dll";
        case FbcSystem::Family::Dos:
            return name + ".dxe";
        case FbcSystem::Family::MacOS:
            return "lib" + name + ".dylib";
        case FbcSystem::Family::Linux:
        case FbcSystem::Family::FreeBSD:
            return "lib" + name + ".so";
        }
    }
    return name;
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
    if (path.has_root_path() || !path.has_filename() || path == "." || !isUnderRoot(m_root->path / path)
        || samePath(path.filename(), ProjectOptions::kFileName)) {
        return false;
    }
    m_sessionFile = file;
    return true;
}

void Project::loadOptions() {
    m_options = ProjectOptions::load(getStateFolder() / ProjectOptions::kFileName);
    m_sources.reset(); // the target decides which files are included
}

void Project::setOptions(ProjectOptions options) {
    if (options == m_options) {
        return;
    }
    const bool isOtherBuild = options.target != m_options.target || options.configurations != m_options.configurations;
    m_options = std::move(options);
    if (isOtherBuild) {
        loadDependencies();
    }
    if (m_projectFile.empty()) {
        return;
    }
    if (const auto path = getStateFolder() / ProjectOptions::kFileName; !m_options.save(path)) {
        wxLogError("Failed to write project options '%s'", toWxString(path));
    }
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

auto Project::getRelativePath(const Node& node) const -> wxString {
    return wxString::FromUTF8(toUtf8(node.path.lexically_relative(m_root->path)));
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
    const auto pathOf = [this](const BuildDependency& dependency) {
        return (m_root->path / toFsPath(dependency.path)).lexically_normal();
    };
    auto& dependencies = m_buildSettings.dependencies;
    std::vector<fs::path> used; // where they are now; before the root changes, as most are relative to it
    for (const auto& dependency : dependencies) {
        const auto path = pathOf(dependency);
        auto moved = rebasePath(path, from, to);
        if (!moved) { // its path may lead through a linked folder
            moved = rebasePath(getFileOf(dependency), canonicalizePath(from), to);
        }
        used.push_back(moved.value_or(path));
    }

    bool isChanged = false;
    if (const auto projectFile = rebasePath(m_projectFile, from, to)) {
        m_projectFile = *projectFile;
        if (const auto root = rebasePath(m_root->path, from, to)) {
            setNodePath(m_root, *root);
            if (m_session != nullptr) {
                m_session->setPath(getSessionPath());
            }
        }
        isChanged = true;
    } else if (auto* node = findByPath(from); node != nullptr && node->path != to) {
        if (const auto* other = findByPath(to); other == nullptr || other == node) {
            if (const auto parent = ensureFolderChain(to.parent_path())) {
                relocate(node, *parent, (*parent)->path / to.filename());
                isChanged = true;
            }
        }
    }
    for (std::size_t index = 0; index < used.size(); index++) {
        if (pathOf(dependencies[index]) != used[index]) {
            dependencies[index].path = relativeFile(m_root->path, used[index]);
            isChanged = true;
        }
    }
    if (isChanged) {
        m_buildSettings.sortDependencies();
        loadDependencies();
        changed();
    }
}

void Project::followDeletion(const fs::path& path) {
    auto settings = m_buildSettings;
    const auto deleted = canonicalizePath(path);
    std::erase_if(settings.dependencies, [&](const BuildDependency& dependency) {
        const auto file = getFileOf(dependency);
        return samePath(file, deleted) || underPath(file, deleted);
    });
    setBuildSettings(std::move(settings));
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

auto Project::findByPath(const fs::path& path) const -> const Node* {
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
        if (replaced->isFolder() || replaced->document()->hasView()) {
            return std::unexpected(Error::Clash);
        }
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

auto Project::releaseDocument(Node* file) -> std::unique_ptr<Document> {
    assert(file != nullptr && file->isFile());
    auto released = std::exchange(file->getFile()->doc, makeDocument(file->path));
    auto& doc = *file->document();
    doc.bindToProject(this, file);
    doc.copyFileOptions(*released);
    return released;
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
    // doesn't linger there.
    if (m_session != nullptr) {
        m_session->forget(node->id);
    }
    if (!node->path.empty()) {
        m_pathMap.erase(spellingKey(node->path));
    }
    if (node == m_mainFile) {
        m_mainFile = nullptr;
    }
    m_scans.erase(node->id);
    m_nodes.erase(node->id);
}

// --- Build settings --------------------------------------------------------

void Project::setBuildSettings(BuildSettings settings) {
    settings.sortDependencies();
    if (settings != m_buildSettings) {
        m_buildSettings = std::move(settings);
        loadDependencies();
        changed();
    }
}

auto Project::getFileOf(const BuildDependency& dependency) const -> fs::path {
    const auto file = (m_root->path / toFsPath(dependency.path)).lexically_normal();
    return isNetworkPath(dependency.path) ? file : canonicalizePath(file);
}

void Project::setMainFile(const Node* file) {
    assert(file == nullptr || file->isFile());
    if (file != m_mainFile) {
        m_mainFile = file;
        changed();
    }
}

auto Project::usableMainFile() const -> const Node* {
    return m_mainFile != nullptr && isSource(*m_mainFile) && usesMainFile(m_buildSettings) ? m_mainFile : nullptr;
}

auto Project::usesMainFile(const BuildSettings& settings) -> bool {
    switch (settings.method) {
    case BuildSettings::Method::MainFile:
        return true;
    case BuildSettings::Method::Makefile:
        return false;
    default:
        return settings.type != BuildSettings::OutputType::StaticLibrary;
    }
}

auto Project::getMainFile(const std::vector<const Node*>& modules) const -> const Node* {
    if (!usesMainFile(m_buildSettings)) {
        return nullptr;
    }
    const auto* chosen = usableMainFile();
    return chosen != nullptr ? chosen : obviousMainFile(modules, m_root->path);
}

auto Project::findMainFile(const BuildSettings& settings) const -> const Node* {
    if (!usesMainFile(settings)) {
        return nullptr;
    }
    std::ignore = getModules(); // reads what changed on disk
    std::vector<const Node*> files;
    collectSources(*m_root, files);
    const auto modules = findModules(files, findLinks(files), nullptr);
    const auto* found = obviousMainFile(modules, m_root->path);
    const bool isAnyFine = settings.type == BuildSettings::OutputType::DynamicLibrary && settings.method != BuildSettings::Method::MainFile;
    return found == nullptr && isAnyFine && !modules.empty() ? modules.front() : found;
}

auto Project::isExcluded(const Node* node) const -> bool {
    for (; node != nullptr; node = node->parent) {
        if (node->excluded) {
            return true;
        }
    }
    return false;
}

void Project::setExcluded(Node* node, const bool excluded) {
    assert(node != nullptr && node != m_root && "the project itself can't be excluded");
    if (node->excluded != excluded) {
        node->excluded = excluded;
        changed();
    }
}

auto Project::isSource(const Node& node) -> bool {
    return node.isFile() && toWxString(node.path.extension()).IsSameAs(".bas", false);
}

auto Project::isResource(const Node& node) -> bool {
    return node.isFile() && toWxString(node.path.extension()).IsSameAs(".rc", false);
}

auto Project::getResources() const -> std::vector<const Node*> {
    std::vector<const Node*> files;
    collectResources(*m_root, files);
    return files;
}

auto Project::getSourceFiles() const -> const SourceFiles& {
    std::vector<const Node*> files;
    collectSources(*m_root, files);
    for (const auto* file : files) {
        if (updateScan(*file)) {
            m_sources.reset();
        }
    }
    if (!m_sources) {
        const auto links = findLinks(files);
        SourceFiles found;
        found.candidates = findModules(files, links, usableMainFile());
        found.modules = found.candidates;
        found.used = found.candidates;
        if (m_buildSettings.method == BuildSettings::Method::MainFile) {
            if (const auto* main = getMainFile(found.candidates)) {
                const auto isAdded = [&](const Node* file) { return file == main || isAddedBySource(*file); };
                found.modules = files;
                std::erase_if(found.modules, [&](const Node* file) { return !isAdded(file); });
                found.used = found.modules;
                for (const auto* module : found.modules) {
                    std::ranges::copy(followLinks(links.includes, module), std::back_inserter(found.used));
                }
            }
        } else if (m_buildSettings.method == BuildSettings::Method::Makefile) {
            found.used = files; // for all that FBIde knows
        }
        m_sources = std::move(found);
    }
    return *m_sources;
}

auto Project::getModules() const -> std::vector<const Node*> {
    return getSourceFiles().modules;
}

auto Project::isUsed(const Node& node) const -> bool {
    if (!canExclude(m_buildSettings)) {
        const bool isMainFileOnly = m_buildSettings.method == BuildSettings::Method::MainFile;
        return !isMainFileOnly || !isResource(node) || isAddedBySource(node);
    }
    return !(node.isFolder() || isResource(node)) || !isExcluded(&node);
}

auto Project::canExclude(const BuildSettings& settings) -> bool {
    return settings.method == BuildSettings::Method::Steps || settings.method == BuildSettings::Method::OneCall;
}

auto Project::isAddedBySource(const Node& node) const -> bool {
    const auto* options = getSourceOptions();
    return options != nullptr && std::ranges::any_of(options->files, [&](const wxString& file) {
        return samePath((m_root->path / toFsPath(file)).lexically_normal(), node.path);
    });
}

auto Project::mentionsCmdline() const -> bool {
    std::ignore = getSourceFiles(); // reads what changed on disk
    return std::ranges::any_of(m_scans | std::views::values, &SourceScan::hasCmdline);
}

auto Project::getSourceOptions(const BuildSettings& settings) const -> const SourceOptions* {
    return settings.isSingleCall() && settings.useCmdline ? &m_sourceOptions : nullptr;
}

auto Project::setSourceOptions(SourceOptions options) const -> bool {
    if (options == m_sourceOptions) {
        return false;
    }
    m_sourceOptions = std::move(options);
    m_sources.reset();
    return true;
}

auto Project::getOutputType() const -> BuildSettings::OutputType {
    const auto* options = getSourceOptions();
    return options != nullptr ? options->type.value_or(m_buildSettings.type) : m_buildSettings.type;
}

auto Project::findLinks(const std::vector<const Node*>& files) const -> Links {
    // Where fbc looks after the folder of the including file: the folder it runs
    // in, and the include folders. These depend on the target, but the tree shows
    // one answer for all: a file counts as included when it is for any of them, or
    // for *Default*. The name of the system is only known to the compiler, so folders
    // with `<$system>` are left as they are and not found.
    std::vector<std::vector<fs::path>> searches;
    const auto used = getUsedIncludes("<$system>", true); // for the chosen target only
    const auto addSearch = [&](const BuildTarget::Id target) {
        std::vector<fs::path> folders { {}, m_root->path };
        auto includes = resolveSettings(m_buildSettings, target, "<$system>", defaultOutputName()).includes;
        std::erase_if(includes, isNetworkPath);
        std::ranges::copy(used, std::back_inserter(includes));
        for (const auto& folder : includes) {
            folders.push_back(m_root->path / toFsPath(folder));
        }
        if (std::ranges::find(searches, folders) == searches.end()) {
            searches.push_back(std::move(folders));
        }
    };
    addSearch({});
    for (const auto& target : m_buildSettings.targets) {
        addSearch(target.id);
    }

    Links links;
    for (const auto* file : files) {
        for (auto& folders : searches) {
            folders.front() = file->path.parent_path();
            for (const auto& target : m_scans[file->id].includes) {
                if (const auto* included = resolveInclude(target, folders)) {
                    links.includes[file].push_back(included);
                    links.includedBy[included].push_back(file);
                }
            }
        }
    }
    return links;
}

auto Project::findModules(const std::vector<const Node*>& files, const Links& links, const Node* main) const -> std::vector<const Node*> {
    std::vector<const Node*> modules;
    const auto isLeftOut = [&](const Node* file) { return canExclude(m_buildSettings) && isExcluded(file); };
    const auto isIncluded = [&](const Node* file) {
        const auto above = followLinks(links.includedBy, file);
        if (above.empty()) {
            return false;
        }
        const auto below = followLinks(links.includes, file);
        return std::ranges::any_of(above, [&](const Node* other) {
            // What an excluded file includes only counts when a built one uses that.
            if (other == file || (other != main && isLeftOut(other))) {
                return false;
            }
            // Of files that include each other, one has to be compiled.
            return !below.contains(other) || other == main || std::ranges::find(modules, other) != modules.end();
        });
    };
    for (const auto* file : files) {
        if (file == main || (isSource(*file) && !isLeftOut(file) && !isIncluded(file))) {
            modules.push_back(file);
        }
    }
    return modules;
}

auto Project::updateScan(const Node& file) const -> bool {
    auto& scan = m_scans[file.id];
    // An entry gets all its values at once on Windows, which is much faster.
    std::error_code ec;
    const fs::directory_entry entry(file.path, ec);
    const auto time = entry.last_write_time(ec);
    const auto size = entry.is_regular_file(ec) ? entry.file_size(ec) : 0;
    if (time == scan.time && size == scan.size) {
        return false;
    }
    auto found = size != 0 ? scanSource(*file.document()) : Scan {};
    if (!found) {
        return false; // in use by another program: try again the next time
    }
    scan.time = time;
    scan.size = size;
    scan.hasCmdline = found->hasCmdline;
    if (found->includes == scan.includes) {
        return false;
    }
    scan.includes = std::move(found->includes);
    return true;
}

auto Project::resolveInclude(const wxString& target, const std::vector<fs::path>& folders) const -> const Node* {
    auto name = target;
    name.Replace("\\", "/"); // fbc accepts both on every platform
    const auto relative = toFsPath(name);
    std::vector<fs::path> earlier;
    for (const auto& folder : folders) {
        auto path = (folder / relative).lexically_normal();
        if (const auto it = m_pathMap.find(spellingKey(path)); it != m_pathMap.end() && it->second->isFile()) {
            // fbc takes the first that exists, which may not belong to the project.
            const bool hidden = std::ranges::any_of(earlier, [](const fs::path& other) {
                std::error_code ec;
                return fs::is_regular_file(other, ec);
            });
            return hidden ? nullptr : it->second;
        }
        earlier.push_back(std::move(path));
    }
    return nullptr;
}

auto Project::defaultOutputName() const -> wxString {
    return toWxString(m_projectFile.stem());
}

auto Project::getOwnSettings(const wxString& system) const -> TargetSettings {
    return resolveSettings(m_buildSettings, m_options.target, system, defaultOutputName());
}

auto Project::getTargetSettings(const FbcSystem& system, const bool isLookup) const -> TargetSettings {
    auto settings = getOwnSettings(system.name);
    if (isLookup) {
        std::erase_if(settings.includes, isNetworkPath);
        auto flags = CompileCommand::tokenizeTemplate(settings.flags);
        for (std::size_t index = flags.size(); index-- > 1;) {
            if (flags[index - 1] == "-i" && isNetworkPath(flags[index])) {
                flags[index] = "."; // the project root, which is searched anyway
            }
        }
        settings.flags = CompileCommand::joinTokens(flags);
    }
    std::ranges::move(getUsedIncludes(system.name, isLookup), std::back_inserter(settings.includes));
    for (const auto* library : findLibraries(true)) {
        std::ranges::move(
            inheritedDefines(library->getOwnSettings(system.name).publicDefines, settings.defines), std::back_inserter(settings.defines)
        );
    }
    return settings;
}

void Project::loadDependencies() {
    m_dependencies = std::make_shared<const ProjectDependencies>(ProjectDependencies::load(*this, m_buildSettings.dependencies));
    m_used = m_dependencies->used;
    m_sources.reset(); // their include folders decide which files are included
}

void Project::refreshDependencies() {
    if (m_dependencies == nullptr || !m_dependencies->isCurrent()) {
        loadDependencies();
    }
}

void Project::addLibraries(const bool throughDynamic, std::vector<const Project*>& found) const {
    using OutputType = BuildSettings::OutputType;
    for (const auto* project : m_used | std::views::reverse) {
        const auto type = project->getOutputType();
        if (type == OutputType::Executable || std::ranges::find(found, project) != found.end()) {
            continue;
        }
        if (type == OutputType::StaticLibrary || throughDynamic) {
            project->addLibraries(throughDynamic, found);
        }
        found.push_back(project);
    }
}

auto Project::findLibraries(const bool throughDynamic) const -> std::vector<const Project*> {
    std::vector<const Project*> found;
    addLibraries(throughDynamic, found); // the other way round
    std::ranges::reverse(found);
    return found;
}

auto Project::getUsedIncludes(const wxString& system, const bool isLookup) const -> std::vector<wxString> {
    std::vector<wxString> folders;
    for (const auto* library : findLibraries(true)) {
        for (const auto& folder : library->getOwnSettings(system).publicIncludes) {
            if (isLookup && isNetworkPath(folder)) { // before it is resolved, as a connected drive can be a network path then
                continue;
            }
            const auto path = (library->m_root->path / toFsPath(folder)).lexically_normal();
            folders.push_back(makePathArgument(path, m_root->path));
        }
    }
    return folders;
}

auto Project::getUsedLibraries(const FbcSystem& system) const -> UsedLibraries {
    using OutputType = BuildSettings::OutputType;
    UsedLibraries result;
    if (getOutputType() == OutputType::StaticLibrary) {
        return result;
    }
    for (const auto* library : findLibraries(false)) { // a dynamic one has the static ones that it uses
        const auto importLibrary = library->getImportLibraryPath(system);
        result.linked.push_back(importLibrary.empty() ? library->getOutputPath(system) : importLibrary);
        if (library->getOutputType() == OutputType::StaticLibrary) {
            for (const auto& folder : library->getOwnSettings(system.name).libraryPaths) {
                result.folders.push_back((library->m_root->path / toFsPath(folder)).lexically_normal());
            }
        }
    }
    for (const auto* library : findLibraries(true)) {
        if (library->getOutputType() == OutputType::DynamicLibrary) {
            result.dynamic.push_back(library->getOutputPath(system));
        }
    }
    return result;
}

auto Project::getOutputPath(const FbcSystem& system) const -> fs::path {
    if (const auto* options = getSourceOptions(); options != nullptr && !options->output.empty()) {
        return (m_root->path / toFsPath(options->output)).lexically_normal();
    }
    const auto settings = getOwnSettings(system.name);
    const auto file = toFsPath(outputFileName(settings.name, getOutputType(), system.family));
    return (m_root->path / toFsPath(settings.output) / file).lexically_normal();
}

auto Project::getImportLibraryPath(const FbcSystem& system) const -> fs::path {
    if (getOutputType() != BuildSettings::OutputType::DynamicLibrary || system.family != FbcSystem::Family::Windows) {
        return {};
    }
    const auto library = getOutputPath(system);
    return library.parent_path() / toFsPath("lib" + toWxString(library.stem()) + ".dll.a");
}

auto Project::hasRunRule() const -> bool {
    const auto* target = getTarget();
    return !(target != nullptr && !target->settings.makeRun.empty() ? target->settings : m_buildSettings.defaults).makeRun.empty();
}

auto Project::getBuildFolder() const -> fs::path {
    const auto* target = getTarget();
    return getStateFolder() / "build" / toFsPath(target != nullptr ? target->id.string() : wxString(kDefaultTargetKey));
}

auto Project::getRunDirectory(const FbcSystem& system) const -> fs::path {
    const auto settings = getOwnSettings(system.name);
    if (const auto* options = getSourceOptions(); options != nullptr && !options->output.empty() && settings.runDir.empty()) {
        return getOutputPath(system).parent_path();
    }
    return (m_root->path / toFsPath(settings.runDir.empty() ? settings.output : settings.runDir)).lexically_normal();
}

auto Project::getResolvedSettings() const -> BuildSettings {
    // Other targets don't matter, and neither does a name that no tag uses. The system
    // follows from the configuration, so its tag can stay.
    auto settings = m_buildSettings;
    settings.targets.clear();
    settings.defaults = getOwnSettings("<$system>");
    return settings;
}

auto Project::getBuildInputs() const -> BuildInputs {
    const auto& config = getCompilerConfig(nullptr);
    const auto* target = getTarget();
    std::vector<BuildSettings> used;
    if (m_dependencies != nullptr) {
        std::ranges::transform(m_dependencies->projects, std::back_inserter(used), [](const auto& project) { return project->getResolvedSettings(); });
    }
    return {
        .settings = getResolvedSettings(),
        .target = target != nullptr ? target->id : BuildTarget::Id {},
        .mainFile = m_mainFile != nullptr ? m_mainFile->id : Node::Id {},
        .compiler = config.path,
        .compileCommand = config.compileCommand,
        .used = std::move(used),
    };
}

auto Project::supports(const Node* node, const Action action) const -> bool {
    assert(node != nullptr);
    switch (action) {
    case Action::AddFolder:
    case Action::AddSourceFile:
    case Action::AddHeaderFile:
    case Action::AddExisting:
        return node->isFolder();
    case Action::Rename:
        return true;
    case Action::Remove:
        return node != m_root;
    case Action::SetMainFile:
        return isSource(*node) && usesMainFile(m_buildSettings);
    case Action::ExcludeFromBuild:
        // The main file is always compiled.
        return canExclude(m_buildSettings) && node != m_root && (node->isFolder() || isSource(*node) || isResource(*node)) && node != usableMainFile();
    case Action::Settings:
        return node == m_root;
    }
    return false;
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

auto Project::getArtefact(const Document* /*doc*/) const -> fs::path {
    return !m_artefact.empty() && m_artefactInputs == getBuildInputs() ? m_artefact : fs::path {};
}

void Project::setArtefact(const Document* /*doc*/, const fs::path& path) {
    m_artefact = path;
    m_artefactInputs = getBuildInputs();
}

auto Project::getConfigurationSlug(const Document* /*doc*/) const -> std::optional<wxString> {
    const auto* target = getTarget();
    auto slug = m_options.getConfiguration(target != nullptr ? target->id : BuildTarget::Id {});
    if (slug.empty()) {
        slug = m_options.getConfiguration({});
    }
    return slug.empty() ? std::nullopt : std::optional { std::move(slug) };
}

void Project::setParameters(wxString parameters) {
    auto options = m_options;
    options.parameters = std::move(parameters);
    setOptions(std::move(options));
}

auto Project::getCapabilities() const -> std::uint8_t {
    const bool isMake = m_buildSettings.method == BuildSettings::Method::Makefile;
    std::uint8_t capabilities = +Capability::Compile | +Capability::Rebuild;
    if (!isMake) {
        capabilities |= +Capability::CompileFile; // else only the makefile knows how
    }
    if (getOutputType() == BuildSettings::OutputType::Executable || (isMake && hasRunRule())) {
        capabilities |= +Capability::CompileAndRun | +Capability::Run;
    }
    return capabilities;
}

// --- Persistence -----------------------------------------------------------

auto Project::saveTo(const fs::path& projectFile) const -> std::expected<void, Error> {
    if (!ProjectFile::write(projectFile, ProjectFile::format(*this))) {
        return std::unexpected(Error::IoError);
    }
    return {};
}

auto Project::read(const fs::path& projectFile, CompilerConfigCatalog& catalog, ConfigManager& config)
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
    return project;
}

auto Project::loadFrom(const fs::path& projectFile, CompilerConfigCatalog& catalog, ConfigManager& config)
    -> std::expected<std::unique_ptr<Project>, ProjectFile::Error> {
    auto loaded = read(projectFile, catalog, config);
    if (!loaded) {
        return loaded;
    }
    auto& project = *loaded;
    project->m_session = std::make_unique<ProjectSession>(project->getSessionPath());
    project->m_session->load();
    project->loadOptions();
    project->loadDependencies();
    return loaded;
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
    // nothing to lose, but only the open project, which has a session, brings it back.
    std::error_code ec;
    const bool isThere = fs::exists(m_projectFile, ec);
    if (!isThere && m_session == nullptr) {
        return std::unexpected(Error::Missing);
    }
    if (mode == SaveMode::KeepOther && isThere) {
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
    m_sources.reset();
    std::ignore = save(); // the listener has it saved again, and reports a failure
    if (m_listener) {
        m_listener();
    }
}

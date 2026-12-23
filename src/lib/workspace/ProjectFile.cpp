//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ProjectFile.hpp"
#include <wx/ffile.h>
#include <wx/sstream.h>
#include "Project.hpp"
#include "config/Version.hpp"
#include "document/Document.hpp"
#include "document/DocumentPath.hpp"

using namespace fbide;

namespace {
using Node = Project::Node;
using Error = ProjectFile::Error;

constexpr auto kFolders = "/folders";
constexpr auto kFiles = "/files";
constexpr auto kOptions = "/options";

/// Parse an id key. `nullopt` unless it is exactly what `Id::string` writes —
/// sections are looked up by that text.
auto parseId(const wxString& text) -> std::optional<Node::Id> {
    try {
        if (const Node::Id id { text }; id && id.string() == text) {
            return id;
        }
    } catch (const std::runtime_error&) { // NOLINT(*-empty-catch): malformed id
    }
    return std::nullopt;
}

// ---------------------------------------------------------------------------
// Reading
// ---------------------------------------------------------------------------

/// Names of the entries (or subgroups) of `group`, collected up front because
/// wxFileConfig's iteration must not be interleaved with other reads.
template<typename First, typename Next>
auto collectNames(wxFileConfig& cfg, const wxString& group, First first, Next next) -> std::vector<wxString> {
    std::vector<wxString> names;
    if (!cfg.HasGroup(group)) {
        return names;
    }
    cfg.SetPath(group);
    wxString name;
    long cookie = 0;
    for (bool more = (cfg.*first)(name, cookie); more; more = (cfg.*next)(name, cookie)) {
        names.push_back(name);
    }
    cfg.SetPath("/");
    return names;
}

auto entryNames(wxFileConfig& cfg, const wxString& group) -> std::vector<wxString> {
    return collectNames(cfg, group, &wxFileConfig::GetFirstEntry, &wxFileConfig::GetNextEntry);
}

auto groupNames(wxFileConfig& cfg, const wxString& group) -> std::vector<wxString> {
    return collectNames(cfg, group, &wxFileConfig::GetFirstGroup, &wxFileConfig::GetNextGroup);
}

/// One `<id>=<name>` line.
struct Entry final {
    wxString key;
    Node::Id id;
    std::filesystem::path name;
};
} // namespace

namespace fbide {
/// Rebuilds the tree top-down from the root sections. Every id may be used
/// once, which also rules out folders that contain themselves.
class ProjectFileReader final {
public:
    ProjectFileReader(wxFileConfig& cfg, Project& project)
    : m_cfg(cfg)
    , m_project(project) {}

    auto read() -> std::expected<void, Error> {
        if (auto result = readFolder(m_project.getRoot(), {}); !result) {
            return result;
        }
        return checkAllSectionsUsed();
    }

private:
    /// Read what the folder stored under `key` contains into `folder`. `key`
    /// is a "/<id>" section suffix, empty for the root.
    auto readFolder(Node* folder, const wxString& key) -> std::expected<void, Error> {
        for (const auto& name : entryNames(m_cfg, kFiles + key)) {
            const auto entry = readEntry(kFiles + key, name);
            if (!entry) {
                return std::unexpected(entry.error());
            }
            const auto path = folder->path / entry->name;
            if (const auto* existing = m_project.findByPath(path)) {
                if (existing->isFolder()) {
                    return std::unexpected(invalidEntry(kFiles + key, name));
                }
                continue; // the same file added on two merged branches
            }
            auto* node = m_project.attachNode(folder, entry->id, path, Node::File {});
            m_cfg.SetPath(kOptions + ("/" + entry->key));
            node->document()->loadSessionAttributes(m_cfg, SessionScope::Project);
            m_cfg.SetPath("/");
        }

        for (const auto& name : entryNames(m_cfg, kFolders + key)) {
            const auto entry = readEntry(kFolders + key, name);
            if (!entry) {
                return std::unexpected(entry.error());
            }
            const auto path = folder->path / entry->name;
            // The same folder added on two merged branches has two ids: read
            // the contents of both into one node.
            auto* node = m_project.findByPath(path);
            if (node == nullptr) {
                node = m_project.attachNode(folder, entry->id, path, Node::Folder {});
            } else if (!node->isFolder()) {
                return std::unexpected(invalidEntry(kFolders + key, name));
            }
            m_folderIds.insert(entry->id);
            if (auto result = readFolder(node, "/" + entry->key); !result) {
                return result;
            }
        }
        return {};
    }

    auto readEntry(const wxString& section, const wxString& key) -> std::expected<Entry, Error> {
        const auto name = m_cfg.Read(section + "/" + key, wxEmptyString);
        const auto id = parseId(key);
        if (!id || !Project::isValidName(name) || !m_ids.insert(*id).second) {
            return std::unexpected(invalidEntry(section, key));
        }
        return Entry { .key = key, .id = *id, .name = toFsPath(name) };
    }

    /// A section nothing refers to means its folder's own line is gone, as
    /// after a bad merge.
    auto checkAllSectionsUsed() const -> std::expected<void, Error> {
        for (const wxString parent : { kFolders, kFiles }) {
            for (const auto& name : groupNames(m_cfg, parent)) {
                const auto id = parseId(name);
                if (id && m_folderIds.contains(*id)) {
                    continue;
                }
                if (const auto section = parent + "/" + name; !entryNames(m_cfg, section).empty()) {
                    return std::unexpected(Error { .kind = Error::Kind::UnknownFolder, .where = header(section) });
                }
            }
        }
        return {};
    }

    /// "/files/x" as it appears in the file: "[files/x]".
    static auto header(const wxString& section) -> wxString {
        return "[" + section.Mid(1) + "]";
    }

    auto invalidEntry(const wxString& section, const wxString& key) const -> Error {
        const auto name = m_cfg.Read(section + "/" + key, wxEmptyString);
        return { .kind = Error::Kind::InvalidEntry, .where = header(section) + " " + key + "=" + name };
    }

    wxFileConfig& m_cfg;
    Project& m_project;
    std::unordered_set<Node::Id, HashIgnoringCase, EqualIgnoringCase> m_ids; ///< Every id seen so far.
    std::unordered_set<Node::Id> m_folderIds;                                ///< Ids that may own sections.
};
} // namespace fbide

namespace {
/// Catch lines wxFileConfig can't be trusted with: it skips two of the three
/// conflict markers, asserts on an entry without a name ("======="), and drops
/// the backslashes of a path.
auto checkLines(const wxString& text) -> std::expected<void, Error> {
    for (auto& line : wxSplit(text, '\n', '\0')) {
        line.Trim().Trim(false);
        if (line.StartsWith("<<<<<<<") || line.StartsWith(">>>>>>>")) {
            return std::unexpected(Error { .kind = Error::Kind::MergeConflict, .where = line });
        }
        if (line.StartsWith("=") || (line.StartsWith("session") && line.Contains("\\"))) {
            return std::unexpected(Error { .kind = Error::Kind::InvalidEntry, .where = line });
        }
    }
    return {};
}
} // namespace

auto ProjectFile::readText(const std::filesystem::path& path) -> std::optional<wxString> {
    wxString text;
    if (wxFFile file; !file.Open(toWxString(path), "rb") || !file.ReadAll(&text, wxConvUTF8)) {
        return std::nullopt;
    }
    // Some editors add a byte order mark, which would become part of the first key.
    if (text.StartsWith(wxString(wxUniChar(0xFEFF)))) {
        text.erase(0, 1);
    }
    // Version control may convert the line ends.
    text.Replace("\r\n", "\n");
    return text;
}

auto ProjectFile::read(const std::filesystem::path& path, Project& project) -> std::expected<wxString, Error> {
    auto text = readText(path);
    if (!text) {
        return std::unexpected(Error { .kind = Error::Kind::Unreadable });
    }
    if (auto result = checkLines(*text); !result) {
        return std::unexpected(std::move(result).error());
    }
    wxStringInputStream in(*text);
    wxFileConfig cfg(in, wxConvUTF8);
    cfg.SetExpandEnvVars(false); // '$' and '%' are legal in file names

    const auto format = cfg.ReadLong("/format", 0);
    if (format < 1) {
        return std::unexpected(Error { .kind = Error::Kind::NotAProject });
    }
    if (format > kFormat) {
        return std::unexpected(Error { .kind = Error::Kind::NewerFormat });
    }

    if (auto name = cfg.Read("/name", wxEmptyString); !name.empty()) {
        project.setName(std::move(name));
    }
    if (const auto session = cfg.Read("/session", wxEmptyString); !session.empty()) {
        // Never let a project overwrite itself or anything outside its folder.
        if (!project.setSessionFile(session) || samePath(project.getSessionPath(), path)) {
            return std::unexpected(Error { .kind = Error::Kind::InvalidEntry, .where = "session=" + session });
        }
    }
    if (auto result = ProjectFileReader(cfg, project).read(); !result) {
        return std::unexpected(std::move(result).error());
    }
    return std::move(*text);
}

// ---------------------------------------------------------------------------
// Writing
// ---------------------------------------------------------------------------

namespace {
/// Section suffix of `node`: "/<id>", or empty for the root.
auto sectionKey(const Node& node) -> wxString {
    return node.parent != nullptr ? "/" + node.id.string() : wxString {};
}

/// Write the `<id>=<name>` lines of `folder` and everything below it — of its
/// subfolders when `folders` is set, else of its files.
void writeEntries(wxFileConfig& cfg, const Node& folder, const bool folders) {
    const auto section = (folders ? kFolders : kFiles) + sectionKey(folder) + "/";
    const auto& children = folder.getFolder()->children;
    for (const auto* child : children) {
        if (child->isFolder() == folders) {
            cfg.Write(section + child->id.string(), child->name());
        }
    }
    for (const auto* child : children) {
        if (child->isFolder()) {
            writeEntries(cfg, *child, folders);
        }
    }
}

/// Write the options of every file below `node`; only what differs from the
/// defaults is stored. Folders have none yet: their one option, the sort order,
/// has a single value.
void writeOptions(wxFileConfig& cfg, const Node& node) {
    if (const auto* folder = node.getFolder()) {
        for (const auto* child : folder->children) {
            writeOptions(cfg, *child);
        }
        return;
    }
    // Encoding, line endings and type override: they affect how the file
    // builds, so they are shared with the project rather than kept per user.
    cfg.SetPath(kOptions + sectionKey(node));
    node.document()->setSessionAttributes(cfg, SessionScope::Project);
    cfg.SetPath("/");
}
} // namespace

auto ProjectFile::format(const Project& project) -> wxString {
    wxFileConfig cfg(wxEmptyString, wxEmptyString, wxEmptyString, wxEmptyString, 0);
    cfg.Write("/format", kFormat);
    cfg.Write("/version", Version::fbide().asString());
    cfg.Write("/name", project.getName());
    cfg.Write("/session", project.getSessionFile());

    const auto& root = *project.getRoot();
    writeEntries(cfg, root, true);
    writeEntries(cfg, root, false);
    writeOptions(cfg, root);

    wxString text;
    wxStringOutputStream buffer(&text, wxConvUTF8);
    cfg.Save(buffer, wxConvUTF8);
    // Save uses the line ends of the platform. Always write '\n', so that a
    // project shared between platforms doesn't change on every line.
    text.Replace("\r\n", "\n");
    return text;
}

auto ProjectFile::write(const std::filesystem::path& path, const wxString& text) -> bool {
    // Replace the file as a whole: writing into it would leave a damaged project
    // behind when that is interrupted. A write-protected file could be replaced
    // too on some platforms, but is protected for a reason.
    const auto name = toWxString(path);
    if (wxFileName::FileExists(name) && !wxFileName::IsFileWritable(name)) {
        return false;
    }
    wxTempFile out(name);
    if (!out.IsOpened()) {
        return false;
    }
    if (out.Write(text, wxConvUTF8) && out.Commit()) {
        return true;
    }
    out.Discard(); // a failed Commit leaves the temporary file behind
    return false;
}

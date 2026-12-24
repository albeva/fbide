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
#include "compiler/CompileCommand.hpp"
#include "config/Value.hpp"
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
constexpr auto kBuild = "/build/";
constexpr auto kTargets = "/targets";
constexpr auto kDependencies = "/dependencies";

/// Names in the file, by the value of the enumeration.
constexpr std::array<const char*, 3> kOutputTypes { "executable", "staticLibrary", "dynamicLibrary" };
constexpr std::array<const char*, 4> kMethods { "steps", "oneCall", "mainFile", "makefile" };
constexpr std::array<const char*, 2> kSubsystems { "console", "gui" };

/// The value of `Enum` that `names` has `text` for.
template<typename Enum, std::size_t N>
auto parseName(const std::array<const char*, N>& names, const wxString& text) -> std::optional<Enum> {
    const auto it = std::ranges::find_if(names, [&](const char* name) { return text == name; });
    return it != names.end() ? std::optional { static_cast<Enum>(it - names.begin()) } : std::nullopt;
}

/// Calls `visit(key, value)` for each of `settings`, a `TargetSettings`, in the order
/// in which they are written.
template<typename Settings, typename Visit>
void visitSettings(Settings& settings, const Visit& visit) {
    visit("name", settings.name);
    visit("output", settings.output);
    visit("subsystem", settings.subsystem);
    visit("includes", settings.includes);
    visit("defines", settings.defines);
    visit("flags", settings.flags);
    visit("libraries", settings.libraries);
    visit("libraryPaths", settings.libraryPaths);
    visit("linkerFlags", settings.linkerFlags);
    visit("assemblerFlags", settings.assemblerFlags);
    visit("cFlags", settings.cFlags);
    visit("runDir", settings.runDir);
    visit("before", settings.before);
    visit("after", settings.after);
    visit("publicIncludes", settings.publicIncludes);
    visit("publicDefines", settings.publicDefines);
    visit("makefile", settings.makefile);
    visit("makeArguments", settings.makeArguments);
    visit("makeBuild", settings.makeBuild);
    visit("makeRun", settings.makeRun);
    visit("makeClean", settings.makeClean);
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
    /// `text` is what `cfg` was read from.
    ProjectFileReader(wxFileConfig& cfg, const wxString& text, Project& project)
    : m_cfg(cfg)
    , m_text(text)
    , m_project(project) {}

    auto read() -> std::expected<void, Error> {
        if (auto result = readFolder(m_project.getRoot(), {}); !result) {
            return result;
        }
        readBuildSettings();
        if (auto result = readTargets(); !result) {
            return result;
        }
        if (auto result = readDependencies(); !result) {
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
            node->excluded = isExcluded(*entry);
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
                node->excluded = isExcluded(*entry);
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
        const auto id = Node::Id::parse(key);
        if (!id || !Project::isValidName(name) || !m_ids.insert(*id).second) {
            return std::unexpected(invalidEntry(section, key));
        }
        return Entry { .key = key, .id = *id, .name = toFsPath(name) };
    }

    auto isExcluded(const Entry& entry) const -> bool {
        return m_cfg.Read(kOptions + ("/" + entry.key) + "/build", wxEmptyString) == "no";
    }

    /// Values that are not valid are left at their default, like the options of a
    /// file.
    void readBuildSettings() {
        if (const auto id = Node::Id::parse(m_cfg.Read(kBuild + wxString("main"), wxEmptyString))) {
            if (const auto* file = m_project.findNode(*id); file != nullptr && file->isFile()) {
                m_project.m_mainFile = file;
            }
        }
        ProjectFile::readBuildSettings(m_cfg, m_project.m_buildSettings);
    }

    /// Unlike a setting, a target or dependency that can't be read has no default.
    /// Dropping it would remove it from the file on the next save.
    auto readTargets() -> std::expected<void, Error> {
        std::vector<BuildTarget> targets;
        const auto written = writtenTargetKeys();
        const auto isSameAs = [](const wxString& key) {
            return [&key](const wxString& other) { return other.IsSameAs(key, false); };
        };
        auto keys = entryNames(m_cfg, kTargets);
        // In the order of the file, where wxFileConfig sorts them.
        std::ranges::stable_sort(keys, {}, [&](const wxString& key) {
            return std::ranges::find_if(written, isSameAs(key)) - written.begin();
        });
        for (const auto& key : keys) {
            const auto id = BuildTarget::Id::parse(key);
            const auto name = m_cfg.Read(kTargets + ("/" + key), wxEmptyString);
            // wxFileConfig keeps only one of those with the same key.
            const bool isTwice = std::ranges::count_if(written, isSameAs(key)) > 1;
            if (!id || name.empty() || isTwice) {
                return std::unexpected(invalidEntry(kTargets, key));
            }
            // The same target may have been added on two merged branches.
            if (std::ranges::none_of(targets, [&](const BuildTarget& other) { return other.name.IsSameAs(name, false); })) {
                targets.push_back({ .id = *id, .name = name, .settings = ProjectFile::readTargetSettings(m_cfg, kTargets + ("/" + key)) });
            }
        }
        if (!targets.empty()) {
            m_project.m_buildSettings.targets = std::move(targets);
        }
        return {};
    }

    /// The ids in `[targets]` as the file has them.
    auto writtenTargetKeys() const -> std::vector<wxString> {
        std::vector<wxString> written;
        bool isTargets = false;
        for (auto& line : wxSplit(m_text, '\n', '\0')) {
            line.Trim().Trim(false);
            if (line.StartsWith("[")) {
                isTargets = line.BeforeFirst(']').IsSameAs("[targets", false);
            } else if (isTargets) {
                written.push_back(line.BeforeFirst('=').Trim());
            }
        }
        return written;
    }

    auto readDependencies() -> std::expected<void, Error> {
        auto& dependencies = m_project.m_buildSettings.dependencies;
        std::unordered_set<wxString> paths;
        for (const auto& key : entryNames(m_cfg, kDependencies)) {
            const auto id = BuildDependency::Id::parse(key);
            const auto path = m_cfg.Read(kDependencies + ("/" + key), wxEmptyString);
            if (!id || path.empty()) {
                return std::unexpected(invalidEntry(kDependencies, key));
            }
            // The same project may have been added on two merged branches.
            if (paths.insert(spellingKey((m_project.getRoot()->path / toFsPath(path)).lexically_normal())).second) {
                dependencies.push_back({ .id = *id, .path = path });
            }
        }
        m_project.m_buildSettings.sortDependencies();
        return {};
    }

    /// A section nothing refers to means its folder's own line is gone, as
    /// after a bad merge.
    auto checkAllSectionsUsed() const -> std::expected<void, Error> {
        for (const wxString parent : { kFolders, kFiles }) {
            for (const auto& name : groupNames(m_cfg, parent)) {
                const auto id = Node::Id::parse(name);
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
    const wxString& m_text;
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

void ProjectFile::readBuildSettings(const wxFileConfig& cfg, BuildSettings& settings) {
    const auto read = [&](const char* key) { return cfg.Read(kBuild + wxString(key), wxEmptyString); };
    settings.type = parseName<BuildSettings::OutputType>(kOutputTypes, read("type")).value_or(settings.type);
    // From before there were other methods.
    const auto method = read("oneCall") == "yes" ? BuildSettings::Method::OneCall : settings.method;
    settings.method = parseMethod(read("method")).value_or(method);
    settings.useCmdline = read("cmdline") != "no";
}

auto ProjectFile::readTargetSettings(const wxFileConfig& cfg, const wxString& section) -> TargetSettings {
    TargetSettings settings;
    const auto read = [&](const char* key) { return cfg.Read(section + "/" + key, wxEmptyString); };
    const auto visitor = Visitor {
        [&](const char* key, wxString& value) { value = read(key); },
        [&](const char* key, std::vector<wxString>& value) { value = CompileCommand::tokenizeTemplate(read(key)); },
        [&](const char* key, std::optional<TargetSettings::Subsystem>& value) {
            value = parseName<TargetSettings::Subsystem>(kSubsystems, read(key));
        },
    };
    visitSettings(settings, visitor);
    return settings;
}

auto ProjectFile::parseMethod(const wxString& name) -> std::optional<BuildSettings::Method> {
    return parseName<BuildSettings::Method>(kMethods, name);
}

auto ProjectFile::getMethodName(const BuildSettings::Method method) -> wxString {
    return kMethods.at(std::to_underlying(method));
}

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
    if (auto result = ProjectFileReader(cfg, *text, project).read(); !result) {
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

/// Write what is set in `settings` to `section`.
void writeSettings(wxFileConfig& cfg, const wxString& section, const TargetSettings& settings) {
    const auto write = [&](const char* key, const wxString& text) {
        if (!text.empty()) {
            cfg.Write(section + key, text);
        }
    };
    const auto visitor = Visitor {
        [&](const char* key, const wxString& value) { write(key, value); },
        [&](const char* key, const std::vector<wxString>& value) { write(key, CompileCommand::joinTokens(value)); },
        [&](const char* key, const std::optional<TargetSettings::Subsystem>& value) {
            write(key, value ? wxString(kSubsystems[std::to_underlying(*value)]) : wxString {});
        },
    };
    visitSettings(settings, visitor);
}

void writeBuildSettings(wxFileConfig& cfg, const Project& project) {
    const auto& settings = project.getBuildSettings();
    const BuildSettings defaults;
    if (const auto* main = project.getChosenMainFile()) {
        cfg.Write(kBuild + wxString("main"), main->id.string());
    }
    if (settings.type != defaults.type) {
        cfg.Write(kBuild + wxString("type"), wxString(kOutputTypes[std::to_underlying(settings.type)]));
    }
    if (settings.method != defaults.method) {
        cfg.Write(kBuild + wxString("method"), wxString(kMethods[std::to_underlying(settings.method)]));
    }
    if (!settings.useCmdline) {
        cfg.Write(kBuild + wxString("cmdline"), wxString("no"));
    }

    if (settings.targets != defaults.targets) {
        for (const auto& target : settings.targets) {
            cfg.Write(kTargets + ("/" + target.id.string()), target.name);
        }
        for (const auto& target : settings.targets) {
            writeSettings(cfg, kTargets + ("/" + target.id.string()) + "/", target.settings);
        }
    }

    for (const auto& [id, path] : settings.dependencies) {
        cfg.Write(kDependencies + ("/" + id.string()), path);
    }
}

/// Write the options of everything below `node`; only what differs from the
/// defaults is stored. The order of a folder is not, as there is only one.
void writeOptions(wxFileConfig& cfg, const Node& node) {
    if (node.excluded) {
        cfg.Write(kOptions + sectionKey(node) + "/build", wxString("no"));
    }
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
    writeBuildSettings(cfg, project);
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

auto fbide::describeLoadError(const ProjectFile::Error& error, const Value& locale) -> wxString {
    const auto key = [&] -> const char* {
        switch (error.kind) {
        case ProjectFile::Error::Kind::Unreadable:
            return "loadFailed";
        case ProjectFile::Error::Kind::NotAProject:
            return "notAProject";
        case ProjectFile::Error::Kind::NewerFormat:
            return "newerFormat";
        case ProjectFile::Error::Kind::MergeConflict:
            return "mergeConflict";
        case ProjectFile::Error::Kind::InvalidEntry:
            return "invalidEntry";
        case ProjectFile::Error::Kind::UnknownFolder:
            return "unknownFolder";
        case ProjectFile::Error::Kind::NetworkPath:
            return "networkPath";
        }
        return "";
    }();
    const auto message = locale.at("project.error").get_or(key, "");
    return error.where.empty() ? message : message + "\n\n" + error.where;
}

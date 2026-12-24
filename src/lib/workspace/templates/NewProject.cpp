//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "NewProject.hpp"
#include <fstream>
#include "compiler/CompilerConfigCatalog.hpp"
#include "document/DocumentPath.hpp"
#include "workspace/Project.hpp"
#include "workspace/ProjectFile.hpp"
using namespace fbide;
namespace fs = std::filesystem;

namespace {
/// Puts the values in place of the placeholders. Works on UTF-8.
class Placeholders final {
public:
    explicit Placeholders(const NewProject& project) {
        add("name", project.name);
        add("identifier", makeIdentifier(project.name));
        add("year", wxString::Format("%d", wxDateTime::Now().GetYear()));
        for (const auto& [key, value] : project.values) {
            add(key, value);
        }
    }

    /// In a single pass, as a value may look like a placeholder.
    [[nodiscard]] auto fill(const std::string_view text) const -> std::string {
        std::string result;
        std::size_t done = 0;
        for (auto at = text.find(kMark); at != std::string_view::npos; at = text.find(kMark, at)) {
            const auto rest = text.substr(at);
            const auto found = std::ranges::find_if(m_values, [&](const auto& entry) { return rest.starts_with(entry.first); });
            if (found == m_values.end()) {
                at++;
                continue;
            }
            result.append(text.substr(done, at - done)).append(found->second);
            at += found->first.size();
            done = at;
        }
        return result.append(text.substr(done));
    }

    [[nodiscard]] auto fill(const wxString& text) const -> wxString {
        return wxString::FromUTF8(fill(std::string_view(text.utf8_string())));
    }

private:
    static constexpr std::string_view kMark = "___";

    void add(const wxString& key, const wxString& value) {
        m_values.emplace_back(std::string(kMark) + key.utf8_string() + std::string(kMark), value.utf8_string());
    }

    std::vector<std::pair<std::string, std::string>> m_values;
};

/// A file or folder of the template, and where it goes.
struct Item final {
    fs::path source;
    fs::path target;
    bool isFolder;
};

/// In the order of `target`, so a folder comes before what is in it.
auto listItems(const NewProject& project, const Placeholders& placeholders) -> std::vector<Item> {
    std::vector<Item> items;
    const auto addFrom = [&](const fs::path& folder) {
        std::error_code ec;
        for (fs::recursive_directory_iterator it { folder, ec }, end; !ec && it != end; it.increment(ec)) {
            const auto relative = wxString::FromUTF8(toUtf8(it->path().lexically_relative(folder)));
            std::error_code failed;
            Item item {
                .source = it->path(),
                .target = (project.folder / toFsPath(placeholders.fill(relative))).lexically_normal(),
                .isFolder = it->is_directory(failed),
            };
            // One for the chosen value replaces the one for all.
            const auto same = std::ranges::find_if(items, [&](const Item& other) { return samePath(other.target, item.target); });
            if (same != items.end()) {
                *same = std::move(item);
            } else {
                items.push_back(std::move(item));
            }
        }
    };
    const auto addFor = [&](const wxString& key, const wxString& value) {
        addFrom(project.source.folder / toFsPath("files." + key + "." + value));
    };
    addFrom(project.source.folder / "files");
    addFor(ProjectTemplate::kMethodKey, ProjectFile::getMethodName(project.method));
    for (const auto& option : project.source.options) {
        const auto value = project.values.find(option.key);
        if (option.type == ProjectTemplate::Option::Type::Choice && value != project.values.end()) {
            addFor(option.key, value->second);
        }
    }
    std::ranges::sort(items, {}, &Item::target);
    return items;
}

/// Writes files and folders, and removes them again unless `keep` is called.
class Writer final {
public:
    NO_COPY_AND_MOVE(Writer)
    Writer() = default;

    ~Writer() {
        for (const auto& path : m_written | std::views::reverse) {
            std::error_code ec;
            fs::remove(path, ec); // a folder only when nobody else has put something there
        }
    }

    void keep() { m_written.clear(); }

    [[nodiscard]] auto makeFolder(const fs::path& folder) -> bool {
        std::error_code ec;
        if (fs::is_directory(folder, ec)) {
            return true;
        }
        const auto parent = folder.parent_path();
        if (parent == folder || parent.empty() || !makeFolder(parent) || !fs::create_directory(folder, ec)) {
            return false;
        }
        m_written.push_back(folder);
        return true;
    }

    [[nodiscard]] auto writeFile(const fs::path& path, const std::string& content) -> bool {
        std::error_code ec;
        if (!makeFolder(path.parent_path()) || fs::exists(path, ec)) {
            return false;
        }
        std::ofstream out(path, std::ios::binary);
        if (!out) {
            return false;
        }
        m_written.push_back(path);
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        out.close();
        return !out.fail();
    }

private:
    std::vector<fs::path> m_written;
};

auto readFile(const fs::path& path) -> std::optional<std::string> {
    std::ifstream in(path, std::ios::binary);
    std::string content { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
    return in.is_open() && !in.bad() ? std::optional { std::move(content) } : std::nullopt;
}

auto findExistingFiles(const NewProject& project, const std::vector<Item>& items) -> std::vector<fs::path> {
    std::vector<fs::path> existing;
    std::error_code ec;
    for (const auto& item : items) {
        if (!item.isFolder && fs::exists(item.target, ec)) {
            existing.push_back(item.target);
        }
    }
    if (const auto file = project.getProjectFile(); fs::exists(file, ec)) {
        existing.push_back(file);
    }
    return existing;
}

/// The settings of the template for this project.
auto makeSettings(const NewProject& project, const Placeholders& placeholders) -> BuildSettings {
    const bool isMake = project.method == BuildSettings::Method::Makefile;
    auto settings = project.source.settings;
    settings.method = project.method;
    const auto targets = std::exchange(settings.targets, {});
    for (const auto& target : targets) {
        BuildTarget added { .id = settings.makeTargetId(), .name = target.name, .settings = target.settings };
        auto& own = added.settings;
        if (!isMake) {
            own.makefile.clear();
            own.makeArguments.clear();
            own.makeBuild.clear();
            own.makeRun.clear();
            own.makeClean.clear();
        } else if (own.makeArguments.empty()) {
            own.makeArguments = { kCompilerForMake };
        }
        changeTexts(own, [&](wxString& text) { text = placeholders.fill(text); });
        settings.targets.push_back(std::move(added));
    }
    return settings;
}
} // namespace

auto fbide::makeIdentifier(const wxString& name) -> wxString {
    wxString result;
    bool hasLetter = false;
    for (const wxUniChar ch : name) {
        const bool isDigit = ch >= '0' && ch <= '9';
        const bool isLetter = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
        if (isDigit && result.empty()) {
            result += '_';
        }
        result += isDigit || isLetter ? ch : wxUniChar('_');
        hasLetter = hasLetter || isDigit || isLetter;
    }
    return hasLetter ? result : wxString("project");
}

auto NewProject::getProjectFile() const -> fs::path {
    return folder / toFsPath(name + ".fbp");
}

auto NewProject::findExisting() const -> std::vector<fs::path> {
    return findExistingFiles(*this, listItems(*this, Placeholders(*this)));
}

auto NewProject::create(CompilerConfigCatalog& catalog, ConfigManager& config) const -> std::expected<fs::path, Error> {
    const auto fail = [](const fs::path& path) { return std::unexpected(Error { .kind = Error::Kind::Failed, .files = { path } }); };
    const Placeholders placeholders(*this);
    const auto items = listItems(*this, placeholders);
    if (auto existing = findExistingFiles(*this, items); !existing.empty()) {
        return std::unexpected(Error { .kind = Error::Kind::Exists, .files = std::move(existing) });
    }

    Writer writer;
    if (!writer.makeFolder(folder)) {
        return fail(folder);
    }
    std::vector<fs::path> paths;
    for (const auto& item : items) {
        // What the user entered may be in the name.
        if (!underPath(item.target, folder.lexically_normal())) {
            return fail(item.target);
        }
        if (item.isFolder) {
            if (!writer.makeFolder(item.target)) {
                return fail(item.target);
            }
        } else {
            auto content = readFile(item.source);
            if (!content) {
                return fail(item.source);
            }
            const bool isText = content->find('\0') == std::string::npos;
            if (!writer.writeFile(item.target, isText ? placeholders.fill(std::string_view(*content)) : *content)) {
                return fail(item.target);
            }
        }
        paths.push_back(item.target);
    }

    // The paths of documents have no links in them, and must be under the root.
    Project project(catalog, config, name, canonicalizePath(folder));
    // Its own folder for the session and options, as other projects may be in the same folder. A name that
    // can't be used for that leaves the default.
    std::ignore = project.setSessionFile(".fbide/" + name + "/session.ini");
    project.addExisting(paths);
    if (!source.mainFile.empty()) {
        project.setMainFile(project.findByPath(project.getRoot()->path / toFsPath(placeholders.fill(source.mainFile))));
    }
    project.setBuildSettings(makeSettings(*this, placeholders));
    const auto file = project.getRoot()->path / getProjectFile().filename();
    if (!project.saveTo(file)) {
        return fail(file);
    }
    writer.keep();
    return file;
}

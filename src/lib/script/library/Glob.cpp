//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/library/Glob.hpp"
#include "script/HostTypes.hpp"
#include "script/Paths.hpp"
#include "script/Token.hpp"
using namespace fbide::script;
namespace fs = std::filesystem;

namespace {

constexpr std::string_view kAnyFolders = "**";

auto hasWildcard(const std::string_view name) -> bool {
    return name.find_first_of("*?") != std::string_view::npos;
}

/// Without the first character of a text in UTF-8.
auto withoutFirst(std::string_view text) -> std::string_view {
    text.remove_prefix(1);
    while (!text.empty() && (static_cast<unsigned char>(text.front()) & 0xC0U) == 0x80U) {
        text.remove_prefix(1);
    }
    return text;
}

/// Lists the files for one pattern.
class Finder final {
public:
    Finder(const Call& call, std::vector<std::string> names)
    : m_call(call)
    , m_names(std::move(names)) {}

    /// Find the names from `index` on in a folder. `folder` is how the script
    /// writes it.
    void find(const fs::path& folder, const std::size_t index) {
        if (m_call.isCancelled()) {
            return;
        }
        const auto& name = m_names[index];
        const auto isLast = index + 1 == m_names.size();
        if (name == kAnyFolders) {
            find(folder, index + 1);
            forEachEntry(folder, [&](const fs::directory_entry& entry, const std::string& entryName) {
                // Not through links, which can lead back up.
                std::error_code error;
                if (!entryName.starts_with('.') && entry.symlink_status(error).type() == fs::file_type::directory) {
                    find(folder / entry.path().filename(), index);
                }
            });
        } else if (hasWildcard(name)) {
            forEachEntry(folder, [&](const fs::directory_entry& entry, const std::string& entryName) {
                if ((!entryName.starts_with('.') || name.starts_with('.')) && matchesName(name, entryName)) {
                    enter(folder / entry.path().filename(), index, isLast);
                }
            });
        } else {
            enter(folder / toPath(name), index, isLast);
        }
    }

    [[nodiscard]] auto take() -> std::vector<std::string> {
        std::ranges::sort(m_files);
        const auto [first, last] = std::ranges::unique(m_files); // Several `**` can find a file twice.
        m_files.erase(first, last);
        return std::move(m_files);
    }

private:
    void enter(const fs::path& path, const std::size_t index, const bool isLast) {
        std::error_code error;
        const auto type = fs::status(resolve(path), error).type();
        if (!isLast) {
            if (type == fs::file_type::directory) {
                find(path, index + 1);
            }
        } else if (type != fs::file_type::directory && type != fs::file_type::not_found && type != fs::file_type::none) {
            m_files.push_back(fromPath(path));
        }
    }

    template<typename Function>
    void forEachEntry(const fs::path& folder, const Function& function) const {
        std::error_code error;
        for (auto it = fs::directory_iterator { resolve(folder), fs::directory_options::skip_permission_denied, error }; !error && it != fs::directory_iterator {}; it.increment(error)) {
            std::string name;
            try {
                name = fromPath(it->path().filename());
            } catch (const std::system_error&) {
                continue; // Windows allows names that aren't valid Unicode.
            }
            function(*it, name);
        }
    }

    [[nodiscard]] auto resolve(const fs::path& path) const -> fs::path { return m_call.folder() / path; }

    const Call& m_call;
    std::vector<std::string> m_names;
    std::vector<std::string> m_files;
};

} // namespace

auto fbide::script::matchesName(std::string_view pattern, std::string_view name) -> bool {
    // After a `*`: what follows it, and the text where that is tried next.
    std::optional<std::pair<std::string_view, std::string_view>> retry;
    while (!name.empty()) {
        if (pattern.starts_with('*')) {
            pattern.remove_prefix(1);
            retry = { pattern, name };
        } else if (pattern.starts_with('?')) {
            pattern.remove_prefix(1);
            name = withoutFirst(name);
        } else if (!pattern.empty() && toLower(pattern.substr(0, 1)) == toLower(name.substr(0, 1))) {
            pattern.remove_prefix(1);
            name.remove_prefix(1);
        } else if (retry) {
            retry->second = withoutFirst(retry->second);
            std::tie(pattern, name) = *retry;
        } else {
            return false;
        }
    }
    return pattern.find_first_not_of('*') == std::string_view::npos;
}

auto fbide::script::glob(const Call& call, const std::string& pattern) -> std::vector<std::string> {
    const auto path = toPath(pattern);
    std::vector<std::string> names;
    for (const auto& part : path.relative_path()) {
        const auto name = fromPath(part);
        if (!name.empty() && !(name == kAnyFolders && !names.empty() && names.back() == kAnyFolders)) {
            names.push_back(name);
        }
    }
    if (names.empty()) {
        return {};
    }
    if (names.back() == kAnyFolders) {
        names.emplace_back("*");
    }
    Finder finder { call, std::move(names) };
    // A drive without a folder, as in `C:*.txt`, means its root.
    finder.find(path.has_root_path() ? path.root_name() / "/" : fs::path {}, 0);
    return finder.take();
}

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/library/DirSearch.hpp"
#include "script/Paths.hpp"
#include "script/library/Glob.hpp"
#ifdef _WIN32
#include <windows.h>
#endif
using namespace fbide::script;
namespace fs = std::filesystem;

namespace {

auto attributesOf(const fs::path& path, [[maybe_unused]] const std::string& name) -> std::int64_t {
    std::int64_t result = 0;
    const auto add = [&](const FileAttribute attribute, const bool isSet) {
        result |= isSet ? static_cast<std::int64_t>(attribute) : 0;
    };
#ifdef _WIN32
    const auto found = GetFileAttributesW(path.c_str());
    if (found == INVALID_FILE_ATTRIBUTES) {
        return 0;
    }
    add(FileAttribute::ReadOnly, (found & FILE_ATTRIBUTE_READONLY) != 0);
    add(FileAttribute::Hidden, (found & FILE_ATTRIBUTE_HIDDEN) != 0);
    add(FileAttribute::System, (found & FILE_ATTRIBUTE_SYSTEM) != 0);
    const auto isDirectory = (found & FILE_ATTRIBUTE_DIRECTORY) != 0;
#else
    std::error_code error;
    const auto status = fs::status(path, error);
    constexpr auto kWrite = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
    add(FileAttribute::ReadOnly, !error && (status.permissions() & kWrite) == fs::perms::none);
    add(FileAttribute::Hidden, name.starts_with('.') && name != "." && name != "..");
    add(FileAttribute::System, fs::is_other(status));
    const auto isDirectory = fs::is_directory(status);
#endif
    add(FileAttribute::Directory, isDirectory);
    // Every file has it, so that a search for folders finds no files.
    add(FileAttribute::Archive, !isDirectory);
    return result;
}

} // namespace

void DirSearch::start(const fs::path& pattern, const std::int64_t allowed) {
    m_entries.clear();
    m_position = 0;
    const auto folder = pattern.parent_path();
    auto filter = fromPath(pattern.filename());
    if (filter == "*.*") {
        filter = "*"; // Also finds names without a dot, everywhere.
    }
    const auto add = [&](const std::string& name) {
        if (!matchesName(filter, name)) {
            return;
        }
        if (const auto attributes = attributesOf(folder / toPath(name), name); (attributes & ~allowed) == 0) {
            m_entries.push_back({ .name = name, .attributes = attributes });
        }
    };

    std::error_code error;
    fs::directory_iterator entries { folder, fs::directory_options::skip_permission_denied, error };
    if (error) {
        return;
    }
    add(".");
    add("..");
    while (entries != fs::directory_iterator {}) {
        if (const auto name = listedName(*entries)) {
            add(*name);
        }
        entries.increment(error);
        if (error) {
            break;
        }
    }
    std::ranges::sort(m_entries, {}, &Entry::name);
}

auto DirSearch::next() -> Entry {
    return m_position < m_entries.size() ? m_entries[m_position++] : Entry {};
}

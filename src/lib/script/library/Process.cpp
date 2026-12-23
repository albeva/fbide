//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/library/Process.hpp"
#include "script/Paths.hpp"
using namespace fbide::script;
namespace fs = std::filesystem;

namespace {

#ifdef _WIN32
constexpr char kPathSeparator = ';';
#else
constexpr char kPathSeparator = ':';
#endif

auto isProgram(const fs::path& path) -> bool {
    std::error_code error;
    const auto status = fs::status(path, error);
#ifdef _WIN32
    return fs::is_regular_file(status);
#else
    constexpr auto kExecute = fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec;
    return fs::is_regular_file(status) && (status.permissions() & kExecute) != fs::perms::none;
#endif
}

} // namespace

auto fbide::script::findProgram(const std::string_view name, const fs::path& folder, const std::string_view searchPath) -> std::optional<fs::path> {
    const auto file = toPath(name);
    if (file.empty()) {
        return std::nullopt;
    }
    std::vector folders { folder };
    if (!file.has_root_path() && !file.has_parent_path()) {
        for (const auto part : std::views::split(searchPath, kPathSeparator)) {
            if (const auto entry = toPath(std::string_view { part.begin(), part.end() }); entry.is_absolute()) {
                folders.push_back(entry);
            }
        }
    }
    for (const auto& start : folders) {
        auto path = (start / file).lexically_normal();
        if (isProgram(path)) {
            return path;
        }
#ifdef _WIN32
        if (!path.has_extension()) {
            path += L".exe";
            if (isProgram(path)) {
                return path;
            }
        }
#endif
    }
    return std::nullopt;
}

auto fbide::script::splitArguments(const std::string_view text) -> std::vector<std::string> {
    std::vector<std::string> arguments;
    bool isInside = false; // An argument has started. It can be empty, as in "".
    bool isQuoted = false;
    for (std::size_t index = 0; index < text.size(); index++) {
        auto ch = text[index];
        if ((ch == ' ' || ch == '\t') && !isQuoted) {
            isInside = false;
            continue;
        }
        if (!isInside) {
            arguments.emplace_back();
            isInside = true;
        }
        if (ch == '"') {
            isQuoted = !isQuoted;
            continue;
        }
        if (ch == '\\' && index + 1 < text.size() && (text[index + 1] == '"' || text[index + 1] == '\\')) {
            index++;
            ch = text[index];
        }
        arguments.back() += ch;
    }
    return arguments;
}

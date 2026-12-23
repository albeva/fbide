//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/library/FolderGuard.hpp"
#include "script/Paths.hpp"
namespace fs = std::filesystem;

namespace {

auto isRoot(const fs::path& folder) -> bool {
    const auto names = std::ranges::count_if(folder.relative_path(), [](const auto& name) { return !name.empty(); });
    // The root of a network drive is `//server/share`.
    const auto isNetwork = folder.root_name().native().size() > 2;
    return names <= (isNetwork ? 1 : 0);
}

/// Whether `folder` is `inner` or one of the folders around it. Asks the file
/// system, as a folder can have several names: links, another case, short names.
auto isAround(const fs::path& folder, fs::path inner) -> bool {
    while (true) {
        std::error_code error;
        if (fs::equivalent(folder, inner, error) && !error) {
            return true;
        }
        auto parent = inner.parent_path();
        if (parent == inner || parent.empty()) {
            return false;
        }
        inner = std::move(parent);
    }
}

} // namespace

auto fbide::script::whyKeepFolder(const fs::path& folder, const std::span<const fs::path> needed) -> std::optional<std::string> {
    std::error_code error;
    const auto real = fs::weakly_canonical(folder, error);
    if (error || isRoot(folder) || isRoot(real)) {
        return "it is the root of a drive";
    }
    for (const auto& path : needed) {
        const auto realPath = fs::weakly_canonical(path, error);
        if (isAround(folder, path) || error || isAround(folder, realPath)) {
            return fromPath(path) + " is needed";
        }
    }
    return std::nullopt;
}

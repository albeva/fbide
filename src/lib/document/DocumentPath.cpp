//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "DocumentPath.hpp"

namespace {
/// Spelling of `path` to compare by.
auto normForCompare(const std::filesystem::path& path) -> wxString {
    wxString str = fbide::toWxString(path);
    while (str.length() > 1 && (str.Last() == '\\' || str.Last() == '/')) {
        str.RemoveLast();
    }
    return wxFileName::IsCaseSensitive() ? str : str.Lower();
}
} // namespace

namespace fbide {

auto canonicalizePath(const std::filesystem::path& path) -> std::filesystem::path {
    if (path.empty()) {
        return path;
    }

    std::error_code ec;
    auto canonical = std::filesystem::weakly_canonical(path, ec);
    if (ec) {
        return path;
    }

    canonical.make_preferred();
    return canonical;
}

auto samePath(const std::filesystem::path& lhs, const std::filesystem::path& rhs) -> bool {
    return normForCompare(lhs) == normForCompare(rhs);
}

auto underPath(const std::filesystem::path& child, const std::filesystem::path& parent) -> bool {
    // Strictly nested: child begins with "parent<sep>". normForCompare yields
    // native separators, so a single wxFILE_SEP_PATH check suffices.
    return normForCompare(child).StartsWith(normForCompare(parent) + wxFILE_SEP_PATH);
}

auto pathKey(const std::filesystem::path& path) -> wxString {
    return normForCompare(canonicalizePath(path));
}

auto rebasePath(const std::filesystem::path& path, const std::filesystem::path& from, const std::filesystem::path& to)
    -> std::optional<std::filesystem::path> {
    if (samePath(path, from)) {
        return to;
    }
    if (!underPath(path, from)) {
        return std::nullopt;
    }
    // Keep the rest of the path with its original case.
    return toFsPath(toWxString(to) + toWxString(path).Mid(normForCompare(from).length()));
}

} // namespace fbide

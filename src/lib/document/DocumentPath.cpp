//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "DocumentPath.hpp"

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

auto spellingKey(const std::filesystem::path& path) -> wxString {
    wxString str = toWxString(std::filesystem::path { path }.make_preferred());
    while (str.length() > 1 && str.Last() == wxFILE_SEP_PATH) {
        str.RemoveLast();
    }
    return wxFileName::IsCaseSensitive() ? str : str.Lower();
}

auto samePath(const std::filesystem::path& lhs, const std::filesystem::path& rhs) -> bool {
    return spellingKey(lhs) == spellingKey(rhs);
}

auto underPath(const std::filesystem::path& child, const std::filesystem::path& parent) -> bool {
    // Strictly nested: child begins with "parent<sep>". Only the root folder "/"
    // ends with a separator already.
    auto prefix = spellingKey(parent);
    if (!prefix.EndsWith(wxFILE_SEP_PATH)) {
        prefix += wxFILE_SEP_PATH;
    }
    const auto key = spellingKey(child);
    return key.length() > prefix.length() && key.StartsWith(prefix);
}

auto pathKey(const std::filesystem::path& path) -> wxString {
    return spellingKey(canonicalizePath(path));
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
    return toFsPath(toWxString(to) + toWxString(path).Mid(spellingKey(from).length()));
}

auto isNetworkPath(const wxString& path) -> bool {
    const auto isSlash = [&](const std::size_t index) { return path[index] == '/' || path[index] == '\\'; };
    return path.length() > 1 && isSlash(0) && isSlash(1);
}

auto makePathArgument(const std::filesystem::path& path, const std::filesystem::path& root) -> wxString {
    const auto relative = path.lexically_relative(root);
    const auto& result = relative.empty() ? path : relative; // empty: on another drive
    // A backslash at the end would take away the quote after it, when a program quotes the path again.
    return toWxString(result.has_filename() ? result : result.parent_path());
}

} // namespace fbide

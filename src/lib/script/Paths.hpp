//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include <stdexcept>
#include <system_error>
#include "script/Diagnostic.hpp"

namespace fbide::script {

/// Path from a script: UTF-8 on every platform, with `/`. Throws for other
/// bytes on Windows, where paths are Unicode.
[[nodiscard]] inline auto toPath(const std::string_view text) -> std::filesystem::path {
    try {
        return std::u8string { text.begin(), text.end() };
    } catch (const std::system_error&) {
        // Its own text doesn't name it, and is in the language of the system.
        throw std::invalid_argument { quote(text) + " isn't valid UTF-8" };
    }
}

/// Path for a script.
[[nodiscard]] inline auto fromPath(const std::filesystem::path& path) -> std::string {
    const auto text = path.generic_u8string();
    return { text.begin(), text.end() };
}

/// Name of a file or folder in a listing. Nullopt when scripts can't have it:
/// Windows allows names that aren't valid Unicode.
[[nodiscard]] inline auto listedName(const std::filesystem::directory_entry& entry) -> std::optional<std::string> {
    try {
        return fromPath(entry.path().filename());
    } catch (const std::system_error&) {
        return std::nullopt;
    }
}

} // namespace fbide::script

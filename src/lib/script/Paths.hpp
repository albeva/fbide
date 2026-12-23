//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"

namespace fbide::script {

/// Path from a script: UTF-8 on every platform, with `/`.
[[nodiscard]] inline auto toPath(const std::string_view text) -> std::filesystem::path {
    return std::u8string { text.begin(), text.end() };
}

/// Path for a script.
[[nodiscard]] inline auto fromPath(const std::filesystem::path& path) -> std::string {
    const auto text = path.generic_u8string();
    return { text.begin(), text.end() };
}

} // namespace fbide::script

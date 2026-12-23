//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"

/// Columns of `Print`, to the output and to files. They count bytes, from 0.
namespace fbide::script {

/// The column after writing `text` at `column`.
[[nodiscard]] inline auto columnAfter(const std::string_view text, const std::size_t column) -> std::size_t {
    const auto lineEnd = text.rfind('\n');
    return lineEnd == std::string_view::npos ? column + text.size() : text.size() - lineEnd - 1;
}

/// Spaces that `,` writes at `column`.
[[nodiscard]] inline auto spacesAt(const std::size_t column) -> std::string {
    constexpr std::size_t kWidth = 14;
    return std::string(kWidth - (column % kWidth), ' ');
}

} // namespace fbide::script

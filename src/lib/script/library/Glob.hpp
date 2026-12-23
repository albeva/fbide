//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"

namespace fbide::script {
class Call;

/// Whether a name matches a pattern with `*` and `?`, both in UTF-8. Ignores the
/// case of A to Z.
[[nodiscard]] auto matchesName(std::string_view pattern, std::string_view name) -> bool;

/**
 * Files that match a pattern, sorted. `*` and `?` match within a name, and `**`
 * any number of folders. Names that start with a dot need a dot in the pattern.
 * A relative pattern gives relative paths. Folders that can't be read count as
 * empty.
 */
[[nodiscard]] auto glob(const Call& call, const std::string& pattern) -> std::vector<std::string>;

} // namespace fbide::script

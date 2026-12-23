//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"

namespace fbide::script {

/// Why a folder must not be deleted with its contents: it is the root of a
/// drive, one of `needed`, or contains one of them. Nullopt when it can be
/// deleted. Follows links, and changes nothing.
[[nodiscard]] auto whyKeepFolder(const std::filesystem::path& folder, std::span<const std::filesystem::path> needed) -> std::optional<std::string>;

} // namespace fbide::script

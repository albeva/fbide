//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "FbcOutput.hpp"

namespace fbide {

/// The files that the resource script `source` uses, such as icons, as nothing lists them. That is
/// every word or quoted text in it that names a file, relative to its folder or to `directory`, which
/// is where the compiler runs. The same for the files that it includes with `#include`.
[[nodiscard]] auto findResourceFiles(const std::filesystem::path& source, const std::filesystem::path& directory)
    -> std::vector<std::filesystem::path>;

/// The message of a resource compiler that starts at `index` of `lines`, or nullopt when there is
/// none. A message can have several lines: `index` then moves to the last one. A relative file name
/// starts at `directory`. Knows GoRC, which comes with fbc for Windows, and windres.
[[nodiscard]] auto takeResourceMessage(const wxArrayString& lines, std::size_t& index, const std::filesystem::path& directory)
    -> std::optional<FbcMessage>;

} // namespace fbide

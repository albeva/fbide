//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
// Re-exported for existing callers — `toFsPath` / `toWxString` now live in
// `utils/PathConversions.hpp` so they're available everywhere, not just
// after pulling in document/DocumentPath.hpp.
#include "utils/PathConversions.hpp"

namespace fbide {

/// Canonical (tidy) form of a filesystem path: absolute, with `.`/`..` and
/// symlinks resolved for any portion that exists on disk (via
/// `std::filesystem::weakly_canonical`). Used for storing/displaying document
/// paths.
///
/// NOTE: this does NOT normalise case, so it is NOT a reliable identity key.
/// `weakly_canonical`'s case-folding is implementation-defined — MSVC reflects
/// the on-disk casing, MinGW/libc++ keep the input casing. To test whether two
/// paths name the same file (case-insensitive FS, symlinks, 8.3 names) use
/// `std::filesystem::equivalent` instead (see `DocumentManager::findByPath`).
///
/// Non-existing portions are kept verbatim, so this is safe to call on a
/// `Save As` target that has not been written yet. Never throws — on
/// `filesystem_error` (invalid encoding, etc.) the input is returned
/// unchanged.
[[nodiscard]] auto canonicalizePath(const std::filesystem::path& path) -> std::filesystem::path;

/// The same text for paths that `samePath` calls the same. Doesn't access the
/// disk, so it can't tell that a link or `..` leads to the same file.
[[nodiscard]] auto spellingKey(const std::filesystem::path& path) -> wxString;

/// Whether two paths are spelled the same, ignoring case where file names do.
/// Unlike `std::filesystem::equivalent` this works for paths that no longer
/// exist, such as the old path of a file that was just renamed or deleted.
[[nodiscard]] auto samePath(const std::filesystem::path& lhs, const std::filesystem::path& rhs) -> bool;

/// Whether `child` is somewhere below the folder `parent`. Compares spelling,
/// like `samePath`.
[[nodiscard]] auto underPath(const std::filesystem::path& child, const std::filesystem::path& parent) -> bool;

/// The same text for every path to one file: symbolic links are resolved, and
/// case doesn't count where file names ignore it. Accesses the disk once, so to
/// find files in a list, compare keys instead of asking
/// `std::filesystem::equivalent` about each pair.
[[nodiscard]] auto pathKey(const std::filesystem::path& path) -> wxString;

/// Where `path` is after `from` was renamed to `to`. `nullopt` when `path` is
/// neither `from` nor below it, so the rename doesn't affect it.
[[nodiscard]] auto rebasePath(
    const std::filesystem::path& path, const std::filesystem::path& from, const std::filesystem::path& to
) -> std::optional<std::filesystem::path>;

/// Whether `path`, as it is written, is on another computer, such as `//server/share`. Only looking there
/// blocks for many seconds when that is off, and else sends it the login of the user. So don't, when the
/// path comes from a project, which may be from anybody.
[[nodiscard]] auto isNetworkPath(const wxString& path) -> bool;

/// `path` as an argument for fbc running in `root`: relative, unless it is on another drive.
[[nodiscard]] auto makePathArgument(const std::filesystem::path& path, const std::filesystem::path& root) -> wxString;

} // namespace fbide

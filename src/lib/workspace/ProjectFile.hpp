//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"

namespace fbide {
class Project;

/**
 * Reads and writes the `.fbp` project file — the only code that knows its
 * layout (INI; see `docs/plans/project-file-format.md`).
 *
 * Folders and files are listed as `<id>=<name>` in a section named after their
 * parent folder's id, so the tree is linked by id alone and a rename or move
 * changes a single line. The project root has no id: its own sections are the
 * plain `[folders]`, `[files]` and `[options]`.
 *
 * Entries are written in tree order, so saving an unchanged project produces
 * the same text and an edit stays a small diff under version control.
 */
class ProjectFile final {
public:
    /// Schema version written to `format=`. Bump on incompatible changes.
    static constexpr long kFormat = 1;

    /// Why a project file could not be loaded.
    struct Error final {
        enum class Kind : std::uint8_t {
            Unreadable,    ///< The file is missing or cannot be read.
            NotAProject,   ///< No valid `format=` — not a project file.
            NewerFormat,   ///< Written by a newer FBIde, in a layout unknown here.
            MergeConflict, ///< Holds conflict markers left by version control.
            InvalidEntry,  ///< Bad id, name or path, or an id used more than once.
            UnknownFolder, ///< A section belongs to a folder the project doesn't list.
        };
        Kind kind;
        wxString where {}; ///< Offending section / entry, to show to the user.
    };

    /// Fill the empty `project` with what is stored in `path`. On
    /// failure the project is left half-built and must be discarded: loading
    /// only part of a damaged file would drop the rest on the next save.
    [[nodiscard]] static auto read(const std::filesystem::path& path, Project& project) -> std::expected<void, Error>;

    /// The text that describes `project`.
    [[nodiscard]] static auto format(const Project& project) -> wxString;

    /// Write `text`, made by `format`, to `path`, replacing the file. False on
    /// an I/O error.
    [[nodiscard]] static auto write(const std::filesystem::path& path, const wxString& text) -> bool;
};

} // namespace fbide

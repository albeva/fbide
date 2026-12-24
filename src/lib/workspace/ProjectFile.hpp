//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "BuildSettings.hpp"
#include "document/TextEncoding.hpp"

namespace fbide {
class Project;
class Value;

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

    /// What a file has when the project stores no encoding or line ends for it.
    /// Part of the format rather than taken from the editor settings, so that
    /// everyone who works on the project reads and writes the same.
    static constexpr TextEncoding kDefaultEncoding = TextEncoding::UTF8;
    static constexpr EolMode kDefaultEolMode = EolMode::LF; ///< See `kDefaultEncoding`.

    /// Why a project file could not be loaded.
    struct Error final {
        enum class Kind : std::uint8_t {
            Unreadable,    ///< The file is missing or cannot be read.
            NotAProject,   ///< No valid `format=` — not a project file.
            NewerFormat,   ///< Written by a newer FBIde, in a layout unknown here.
            MergeConflict, ///< Holds conflict markers left by version control.
            InvalidEntry,  ///< Bad id, name or path, or an id used more than once.
            UnknownFolder, ///< A section belongs to a folder the project doesn't list.
            NetworkPath,   ///< On another computer, see `isNetworkPath`. Only for a dependency, which is not looked at then.
        };
        Kind kind;
        wxString where {}; ///< Offending section / entry, to show to the user.
    };

    /// The text stored in `path`, in the form that `format` makes: without byte
    /// order mark, and with '\n' line ends. `nullopt` when it can't be read.
    [[nodiscard]] static auto readText(const std::filesystem::path& path) -> std::optional<wxString>;

    /// Fill the empty `project` with what is stored in `path`, and return the
    /// text that was read. On failure the project is left half-built and must be
    /// discarded: loading only part of a damaged file would drop the rest on the
    /// next save.
    [[nodiscard]] static auto read(const std::filesystem::path& path, Project& project) -> std::expected<wxString, Error>;

    /// The text that describes `project`.
    [[nodiscard]] static auto format(const Project& project) -> wxString;

    /// Write `text`, made by `format`, to `path`, replacing the file. False on
    /// an I/O error, which leaves the file as it was.
    [[nodiscard]] static auto write(const std::filesystem::path& path, const wxString& text) -> bool;

    // For project templates, which name the settings as a project file does.

    /// Take the output type, the method and the use of `#cmdline` from `[build]`. What isn't there, or isn't
    /// valid, stays as it is.
    static void readBuildSettings(const wxFileConfig& cfg, BuildSettings& settings);
    /// The settings of a target in `section`, such as `/targets/q7Lm2Xc`.
    [[nodiscard]] static auto readTargetSettings(const wxFileConfig& cfg, const wxString& section) -> TargetSettings;
    /// The method that `method=` calls `name`, and the reverse.
    [[nodiscard]] static auto parseMethod(const wxString& name) -> std::optional<BuildSettings::Method>;
    [[nodiscard]] static auto getMethodName(BuildSettings::Method method) -> wxString;
};

/// The text to show for `error`, in the language of `locale`.
[[nodiscard]] auto describeLoadError(const ProjectFile::Error& error, const Value& locale) -> wxString;

} // namespace fbide

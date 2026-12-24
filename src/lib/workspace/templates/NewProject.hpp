//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "ProjectTemplate.hpp"

namespace fbide {
class CompilerConfigCatalog;

/**
 * A project to create from a template, and what does that.
 *
 * These placeholders are replaced in the files, their names and the settings:
 *
 *   ___name___          the name of the project
 *   ___identifier___    the name as it can be used in code
 *   ___year___          this year
 *   ___<key>___         what the user entered for an option of the template
 *
 * Each one is a valid name in FreeBASIC, so the files of a template can be opened and
 * formatted like any other. What isn't one of these stays as it is.
 */
struct NewProject final {
    ProjectTemplate source;
    wxString name;                ///< A valid file name.
    std::filesystem::path folder; ///< The root of the project. Need not exist.
    BuildSettings::Method method = BuildSettings::Method::Steps;
    std::unordered_map<wxString, wxString> values {}; ///< For the options, by key.

    struct Error final {
        enum class Kind : std::uint8_t {
            Exists, ///< Files that the project would have are there already.
            Failed, ///< A file or folder can't be read or written.
        };
        Kind kind;
        std::vector<std::filesystem::path> files;
    };

    /// The `.fbp` that it gets.
    [[nodiscard]] auto getProjectFile() const -> std::filesystem::path;

    /// The files it would write that are on disk already. `create` never replaces a file.
    [[nodiscard]] auto findExisting() const -> std::vector<std::filesystem::path>;

    /// Write the files, then the `.fbp`, and return the path of that. When something goes wrong, what was
    /// written is removed again.
    [[nodiscard]] auto create(CompilerConfigCatalog& catalog, ConfigManager& config) const -> std::expected<std::filesystem::path, Error>;
};

/// `name` with everything replaced that can't be in the name of a variable or function.
[[nodiscard]] auto makeIdentifier(const wxString& name) -> wxString;

} // namespace fbide

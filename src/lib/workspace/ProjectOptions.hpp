//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "BuildSettings.hpp"

namespace fbide {

/**
 * What the user chose for building and running a project on this computer.
 * Stored in `options.ini` next to the session file: unlike the session, it can't
 * be restored by just opening some tabs again.
 */
struct ProjectOptions final {
    BuildTarget::Id target {}; ///< What to build. Invalid for *Default*, as is one that the project doesn't have.
    wxString parameters {};    ///< Command line parameters for the program.
    /// Slugs of the compiler configurations by target; that of *Default* has the invalid id.
    std::map<BuildTarget::Id, wxString> configurations {};

    auto operator==(const ProjectOptions&) const -> bool = default;

    /// Slug of the configuration that the user chose for a target; empty for none, which
    /// means that of *Default*, and for *Default* the active one of FBIde.
    [[nodiscard]] auto getConfiguration(BuildTarget::Id id) const -> wxString;
    /// Choose it; empty for none.
    void setConfiguration(BuildTarget::Id id, const wxString& slug);

    /// Read `path`. What is missing or invalid has its default.
    [[nodiscard]] static auto load(const std::filesystem::path& path) -> ProjectOptions;

    /// Write to `path`, creating its folder. False when that failed.
    [[nodiscard]] auto save(const std::filesystem::path& path) const -> bool;
};

/// Create the folder `dir` for the state that a project keeps per user. When this
/// creates a `.fbide` folder, it gets a `.gitignore` that keeps all of it out of
/// version control. Errors show when something is written to the folder.
void createStateFolder(const std::filesystem::path& dir);

} // namespace fbide

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "workspace/BuildSettings.hpp"

namespace fbide {
class ConfigManager;

/**
 * A kind of project that the user can create: a folder with
 *
 *   template.ini               what is below
 *   template.ico               the icon
 *   files/                     the files of the project
 *   files.<option>.<value>/    more of them, for one value of a choice
 *
 * Placeholders such as `___name___` in the names and the contents of the files, and in
 * `template.ini`, are replaced; see `NewProject`. There is no code for a single template
 * anywhere. See `docs/project-templates.md` for how to make one.
 */
struct ProjectTemplate final {
    /// Something else to ask the user, `[options/<key>]`. The answer replaces `___<key>___`.
    struct Option final {
        enum class Type : std::uint8_t {
            Text,
            Folder,
            Choice,
        };

        wxString key;
        Type type = Type::Text;
        wxString label;
        wxString value {};                ///< What it is at first.
        std::vector<wxString> choices {}; ///< For `Type::Choice`, never empty then.
        bool isRequired = false;
    };

    /// The key of the build method, as if that were a choice: `files.method.makefile`.
    static constexpr auto kMethodKey = "method";

    std::filesystem::path folder;
    wxString id; ///< Name of the folder.
    wxString name;
    int order = 0;                                 ///< Those with a lower one come first.
    std::vector<BuildSettings::Method> methods {}; ///< What can build it. Never empty.
    std::vector<Option> options {};
    BuildSettings settings {}; ///< Of the new project, with placeholders. The ids of the targets have no meaning.
    wxString mainFile {};      ///< Path in the project, with placeholders. May be empty.

    [[nodiscard]] auto getIconFile() const -> std::filesystem::path { return folder / "template.ico"; }

    /// `nullopt` when there is no `template.ini` in the folder.
    [[nodiscard]] static auto load(const std::filesystem::path& folder) -> std::optional<ProjectTemplate>;

    /// All of them, in the order to show them.
    [[nodiscard]] static auto loadAll(const ConfigManager& config) -> std::vector<ProjectTemplate>;
};

} // namespace fbide

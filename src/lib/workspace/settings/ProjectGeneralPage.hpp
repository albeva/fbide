//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "ui/controls/Panel.hpp"
#include "workspace/Project.hpp"

namespace fbide {

/// What applies to the project as a whole, and what the user chose for it on this
/// computer.
class ProjectGeneralPage final : public Panel {
public:
    NO_COPY_AND_MOVE(ProjectGeneralPage)

    /// Construct without populating widgets; `create()` builds the UI. Changes
    /// the output type in `settings` at once, which belong to the dialog.
    ProjectGeneralPage(Context& ctx, wxWindow* parent, Project& project, BuildSettings& settings);
    /// Build the page widgets.
    void create() override;
    /// Reject an empty name; focuses the field and surfaces a warning.
    auto validate() -> bool override;
    /// Store everything but the output type with the project. Called after a
    /// successful validate() from every panel in the dialog.
    void apply() override;

private:
    /// Fill the list of main files.
    void createMainFiles();
    /// Show which main file is found for the output type.
    void updateMainFile();

    Project& m_project;                            ///< The project being configured.
    BuildSettings& m_settings;                     ///< What the dialog edits.
    wxString m_name;                               ///< Bound to the name field; committed on apply().
    wxString m_parameters;                         ///< Bound to the field.
    std::vector<const Project::Node*> m_mainFiles; ///< The entries of `m_mainFile`; the first one is null.
    std::vector<wxString> m_configurations;        ///< The slugs of the entries of `m_configuration`.
    int m_usedConfiguration = 0;                   ///< The entry that was selected at first.
    Unowned<wxTextCtrl> m_nameField;               ///< Held to focus on a validation error.
    Unowned<wxChoice> m_mainFile;
    Unowned<wxChoice> m_configuration;
    Unowned<wxChoice> m_profile;
};

} // namespace fbide

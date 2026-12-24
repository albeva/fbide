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
    /// `settings` and `options` at once, which belong to the dialog.
    ProjectGeneralPage(Context& ctx, wxWindow* parent, Project& project, BuildSettings& settings, ProjectOptions& options);
    /// Build the page widgets.
    void create() override;
    /// Enable what makes sense for the method, and show what `#cmdline` in the main file decides. fbc is
    /// asked for that when the dialog opens.
    void updateMethod();
    /// Reject an empty name; focuses the field and surfaces a warning.
    auto validate() -> bool override;
    /// Store the name and the main file with the project. Called after a successful
    /// validate() from every panel in the dialog.
    void apply() override;

private:
    /// Fill the list of main files.
    void createMainFiles();
    /// Show which main file is found for the output type.
    void updateMainFile();
    /// The user chose another method.
    void setMethod(BuildSettings::Method method);

    Project& m_project;                            ///< The project being configured.
    BuildSettings& m_settings;                     ///< What the dialog edits.
    ProjectOptions& m_options;                     ///< The same.
    wxString m_name;                               ///< Bound to the name field; committed on apply().
    std::vector<const Project::Node*> m_mainFiles; ///< The entries of `m_mainFile`; the first one is null.
    Unowned<wxTextCtrl> m_nameField;               ///< Held to focus on a validation error.
    Unowned<wxChoice> m_mainFile;
    Unowned<wxChoice> m_type;
    Unowned<wxCheckBox> m_cmdline;
    Unowned<wxStaticText> m_sourceOptions; ///< Those of `#cmdline`, when there are any.
};

} // namespace fbide

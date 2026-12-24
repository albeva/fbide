//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "ui/controls/Panel.hpp"
#include "workspace/BuildSettings.hpp"

namespace fbide {
class Project;

/// The projects that this one uses. One that can't be built is red and has the reason.
class ProjectDependenciesPage final : public Panel {
public:
    NO_COPY_AND_MOVE(ProjectDependenciesPage)

    /// Construct without populating widgets; `create()` builds the UI. Changes the
    /// dependencies of `settings`, which belong to the dialog.
    ProjectDependenciesPage(Context& ctx, wxWindow* parent, const Project& project, BuildSettings& settings);
    /// Build the page widgets.
    void create() override;
    /// Nothing to do, as all changes are in what the dialog edits.
    void apply() override {}

private:
    /// Append a row for `dependency`, which is loaded for that.
    void showRow(const BuildDependency& dependency);
    /// Let the user choose a project file, and add that.
    void chooseDependency();
    /// Let the user create a project, and add that.
    void createDependency();
    /// Add the project whose `.fbp` is at `path`, and select it.
    void addDependency(const wxString& path);
    void removeDependency();
    void updateRemoveButton();

    [[nodiscard]] auto tr(const wxString& key) const -> wxString;

    const Project& m_project;
    BuildSettings& m_settings;
    Unowned<wxListView> m_list; ///< A row for each of the dependencies, in the same order.
    Unowned<wxBitmapButton> m_removeButton;
};

} // namespace fbide

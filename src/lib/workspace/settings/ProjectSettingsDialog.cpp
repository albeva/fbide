//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ProjectSettingsDialog.hpp"
#include "ProjectBuildPage.hpp"
#include "ProjectDependenciesPage.hpp"
#include "ProjectGeneralPage.hpp"
#include "app/Context.hpp"
#include "compiler/CompilerManager.hpp"
#include "workspace/Project.hpp"
#include "workspace/WorkspaceManager.hpp"
using namespace fbide;

ProjectSettingsDialog::ProjectSettingsDialog(wxWindow* parent, Context& ctx, Project& project)
: wxDialog(
      parent, wxID_ANY, ctx.tr("project.settings.title"),
      wxDefaultPosition, wxDefaultSize,
      wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER
  )
, m_ctx(ctx)
, m_project(project)
, m_settings(project.getBuildSettings())
, m_options(static_cast<const Project&>(ctx.getWorkspaceManager().getBuildProject(project)).getOptions()) {}

ProjectSettingsDialog::~ProjectSettingsDialog() = default;

void ProjectSettingsDialog::create() {
    m_notebook = make_unowned<wxNotebook>(this, wxID_ANY);

    m_generalPage = make_unowned<ProjectGeneralPage>(m_ctx, m_notebook, m_project, m_settings, m_options);
    m_generalPage->create();
    m_notebook->AddPage(m_generalPage, m_ctx.tr("project.settings.general"));

    m_buildPage = make_unowned<ProjectBuildPage>(m_ctx, m_notebook, m_project, m_settings, m_options);
    m_buildPage->create();
    m_notebook->AddPage(m_buildPage, m_ctx.tr("project.settings.build"));

    m_dependenciesPage = make_unowned<ProjectDependenciesPage>(m_ctx, m_notebook, m_project, m_settings);
    m_dependenciesPage->create();
    m_notebook->AddPage(m_dependenciesPage, m_ctx.tr("project.settings.dependencies.title"));

    m_notebook->Bind(wxEVT_NOTEBOOK_PAGE_CHANGED, [this](wxBookCtrlEvent& event) {
        event.Skip();
        if (event.GetEventObject() == m_notebook) { // and not the one in it
            m_buildPage->updateVisibility();        // the output type or the method may have changed
        }
    });

    // The answer comes a moment later, and maybe after the dialog.
    m_ctx.getCompilerManager().refreshSourceOptions(m_project, [dialog = wxWeakRef<ProjectSettingsDialog>(this)] {
        if (dialog) {
            dialog->m_generalPage->updateMethod();
            dialog->m_buildPage->updateVisibility();
        }
    });

    const auto mainSizer = make_unowned<wxBoxSizer>(wxVERTICAL);
    mainSizer->Add(m_notebook, 1, wxEXPAND | wxALL, 5);
    mainSizer->Add(CreateStdDialogButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 5);
    SetSizerAndFit(mainSizer);
    Centre();

    Bind(
        wxEVT_BUTTON,
        [this](wxCommandEvent&) {
            if (applyChanges()) {
                EndModal(wxID_OK);
            }
        },
        wxID_OK
    );
    Bind(
        wxEVT_BUTTON,
        [this](wxCommandEvent&) { EndModal(wxID_CANCEL); },
        wxID_CANCEL
    );
}

auto ProjectSettingsDialog::applyChanges() -> bool {
    if (!m_generalPage->validate() || !m_buildPage->validate() || !m_dependenciesPage->validate()) {
        return false;
    }
    m_generalPage->apply();
    m_buildPage->apply();
    m_dependenciesPage->apply();
    m_project.setBuildSettings(m_settings);
    if (m_ctx.getWorkspaceManager().hasOwnOptions(m_project)) { // else they come from its user
        m_project.setOptions(m_options);
    }
    m_ctx.getCompilerManager().refreshConfigurationCombo();
    return true;
}

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ProjectDependenciesPage.hpp"
#include "SettingsText.hpp"
#include "app/Context.hpp"
#include "config/ConfigManager.hpp"
#include "document/DocumentPath.hpp"
#include "workspace/ProjectDependencies.hpp"
#include "workspace/WorkspaceManager.hpp"
using namespace fbide;

namespace {
/// Widths of the columns: path, name or reason, and type of the output.
constexpr std::array kColumnWidths { 210, 210, 150 };
constexpr unsigned long kProblemOnLight = 0x2828C8; // 0xBBGGRR, as for missing files in the tree
constexpr unsigned long kProblemOnDark = 0x7878FF;
} // namespace

ProjectDependenciesPage::ProjectDependenciesPage(Context& ctx, wxWindow* parent, const Project& project, BuildSettings& settings)
: Panel(ctx, wxID_ANY, parent)
, m_project(project)
, m_settings(settings) {}

auto ProjectDependenciesPage::tr(const wxString& key) const -> wxString {
    return getContext().tr("project.settings.dependencies." + key);
}

void ProjectDependenciesPage::create() {
    vbox({ .proportion = 1, .margin = false }, [&] {
        text(tr("list"));
        m_list = make_unowned<wxListView>(currentParent(), wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLC_REPORT | wxLC_SINGLE_SEL);
        m_list->SetName("dependencies.list");
        int width = 0;
        for (std::size_t column = 0; column < kColumnWidths.size(); column++) {
            m_list->AppendColumn(tr(std::array { "path", "name", "type" }.at(column)), wxLIST_FORMAT_LEFT, FromDIP(kColumnWidths.at(column)));
            width += FromDIP(kColumnWidths.at(column));
        }
        m_list->SetMinSize(wxSize(width + wxSystemSettings::GetMetric(wxSYS_VSCROLL_X), -1));
        m_list->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent&) { updateRemoveButton(); });
        m_list->Bind(wxEVT_LIST_ITEM_DESELECTED, [this](wxListEvent&) { updateRemoveButton(); });
        add(m_list, { .proportion = 1 });

        hbox({ .margin = false }, [&] {
            const auto addButton = iconButton(wxART_NEW, tr("add"));
            addButton->SetName("dependencies.add");
            addButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { chooseDependency(); });
            m_removeButton = iconButton(wxART_DELETE, tr("remove"));
            m_removeButton->SetName("dependencies.remove");
            m_removeButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { removeDependency(); });
            const auto createButton = button(tr("create"));
            createButton->SetName("dependencies.create");
            createButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { createDependency(); });
        });
    });
    for (const auto& dependency : m_settings.dependencies) {
        showRow(dependency);
    }
    updateRemoveButton();
    SetSizerAndFit(currentSizer());
}

void ProjectDependenciesPage::showRow(const BuildDependency& dependency) {
    const auto loaded = ProjectDependencies::load(m_project, { dependency });
    wxString name;
    wxString type;
    if (!loaded.used.empty()) {
        const auto& project = *loaded.used.front();
        name = project.getName();
        type = getContext().tr(wxString("project.settings.") + std::array { "executable", "staticLibrary", "dynamicLibrary" }.at(std::to_underlying(project.getBuildSettings().type)));
    }
    if (!loaded.problems.empty()) {
        const auto& problem = loaded.problems.front();
        wxString reason;
        if (!problem.error) {
            reason = tr("loop");
        } else if (loaded.used.empty()) {
            reason = describeLoadError(*problem.error, getContext().getConfigManager().locale()).BeforeFirst('\n');
        } else {
            reason = wxString::Format(tr("usesUnreadable"), toWxString(problem.files.back().filename()));
        }
        name += (name.empty() ? "" : ": ") + reason;
    }

    const auto row = m_list->InsertItem(m_list->GetItemCount(), dependency.path);
    m_list->SetItem(row, 1, name);
    m_list->SetItem(row, 2, type);
    if (!loaded.problems.empty()) {
        const bool isDark = m_list->GetBackgroundColour().GetLuminance() < 0.5;
        m_list->SetItemTextColour(row, wxColour(isDark ? kProblemOnDark : kProblemOnLight));
    }
}

void ProjectDependenciesPage::chooseDependency() {
    const auto& root = m_project.getRoot()->path;
    auto& config = getContext().getConfigManager();
    wxFileDialog dlg(this, tr("choose"), toWxString(root), "", config.filePatterns({ "fbproject" }), wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dlg.ShowModal() != wxID_OK) {
        return;
    }
    const auto file = canonicalizePath(toFsPath(dlg.GetPath()));
    auto path = relativeFile(root, file);
    if (isNetworkPath(path)) {
        path = relativeFile(root, toFsPath(dlg.GetPath())); // may have been picked from a connected drive
    }
    const auto refuse = [&](const wxString& message) {
        wxMessageBox(message, getContext().tr("project.settings.title"), wxICON_WARNING | wxOK, this);
    };

    auto& dependencies = m_settings.dependencies;
    const auto key = pathKey(file);
    if (key == pathKey(m_project.getProjectFile())) {
        refuse(tr("itself"));
        return;
    }
    if (std::ranges::any_of(dependencies, [&](const BuildDependency& other) { return !isNetworkPath(other.path) && pathKey(root / toFsPath(other.path)) == key; })) {
        refuse(wxString::Format(tr("taken"), toWxString(file)));
        return;
    }

    // One that only has a problem further down can be added, and the list says so.
    const auto loaded = ProjectDependencies::load(m_project, { BuildDependency { .id = BuildDependency::Id::generate(), .path = path } });
    const auto problem = std::ranges::find_if(loaded.problems, [&](const DependencyProblem& other) { return !other.error || loaded.used.empty(); });
    if (problem != loaded.problems.end()) {
        refuse(describeProblem(*problem, config.locale()));
        return;
    }
    addDependency(path);
}

void ProjectDependenciesPage::addDependency(const wxString& path) {
    m_settings.addDependency(path);
    showRow(m_settings.dependencies.back());
    const auto row = m_list->GetItemCount() - 1;
    m_list->Select(row);
    m_list->Focus(row);
}

void ProjectDependenciesPage::createDependency() {
    if (const auto file = getContext().getWorkspaceManager().createDependency(wxGetTopLevelParent(this), m_project)) {
        addDependency(relativeFile(m_project.getRoot()->path, *file));
    }
}

void ProjectDependenciesPage::removeDependency() {
    const auto row = m_list->GetFirstSelected();
    if (row == wxNOT_FOUND) {
        return;
    }
    m_settings.dependencies.erase(m_settings.dependencies.begin() + row);
    m_list->DeleteItem(row);
    if (const auto count = m_list->GetItemCount(); count != 0) {
        m_list->Select(std::min<long>(row, count - 1));
    }
    updateRemoveButton();
}

void ProjectDependenciesPage::updateRemoveButton() {
    m_removeButton->Enable(m_list->GetFirstSelected() != wxNOT_FOUND);
}

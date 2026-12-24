//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "NewProject.hpp"

class wxListView;
class wxSimplebook;

namespace fbide {
class Context;
class Project;

/**
 * Asks what project to create: first for the template, then for the name, the folder and what else
 * the template wants to know. Doesn't create it, see `NewProject::create`.
 *
 * It can be shown again after `wxID_OK`, with everything as the user has left it, when the project
 * could not be created.
 */
class NewProjectDialog final : public wxDialog {
public:
    NO_COPY_AND_MOVE(NewProjectDialog)

    /// What becomes of the new project.
    enum class Purpose : std::uint8_t {
        Open,       ///< The user opens it. When another project is open, they can have that use it instead.
        Dependency, ///< `user` uses it.
    };

    /// `user` is null when no project is open. It must exist as long as the dialog.
    NewProjectDialog(wxWindow* parent, Context& ctx, const Project* user, Purpose purpose);
    ~NewProjectDialog() override;

    /// Create the controls. Call this before `ShowModal`.
    void create();

    /// What the user wants.
    [[nodiscard]] auto getProject() const -> const NewProject& { return m_project; }
    [[nodiscard]] auto getPurpose() const -> Purpose { return m_purpose; }

private:
    [[nodiscard]] auto tr(const wxString& key) const -> wxString;
    /// The name of a template, in the language of the user when it comes with FBIde.
    [[nodiscard]] auto getName(const ProjectTemplate& source) const -> wxString;

    void createList();
    void createButtons(wxSizer* sizer);

    /// The controls of the second page, which depend on the template.
    void createDetails();
    /// A row of the second page.
    void addRow(wxFlexGridSizer* form, const wxString& label, wxWindow* field, wxWindow* button = nullptr);
    /// `value` follows the field.
    auto createTextField(const wxString& name, wxString& value) -> wxTextCtrl*;
    void addFolderRow(wxFlexGridSizer* form, const wxString& label, const wxString& name, wxString& value);
    void addOption(wxFlexGridSizer* form, const ProjectTemplate::Option& option);

    void showTemplates();
    void showDetails();
    /// Enable the button that goes on when everything that is needed is there.
    void updateButtons();
    /// Take over what the user has entered.
    void updateProject();
    void finish();
    void showProblem(const wxString& message);

    Context& m_ctx;
    const Project* m_user;
    Purpose m_purpose;
    bool m_isDependency; ///< The user can't choose `m_purpose`.
    std::vector<ProjectTemplate> m_templates;

    // What the user has entered.
    wxString m_name;
    wxString m_location;
    bool m_hasFolder = true; ///< Create a folder with the name of the project in `m_location`.
    std::unordered_map<wxString, wxString> m_values;
    NewProject m_project;

    wxSimplebook* m_book = nullptr;
    wxListView* m_list = nullptr;
    wxPanel* m_details = nullptr;
    wxTextCtrl* m_nameField = nullptr;
    wxButton* m_back = nullptr;
    wxButton* m_next = nullptr;
};

} // namespace fbide

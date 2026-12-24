//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ProjectGeneralPage.hpp"
#include "app/Context.hpp"
#include "workspace/WorkspaceManager.hpp"
using namespace fbide;

ProjectGeneralPage::ProjectGeneralPage(Context& ctx, wxWindow* parent, Project& project, BuildSettings& settings, ProjectOptions& options)
: Panel(ctx, wxID_ANY, parent)
, m_project(project)
, m_settings(settings)
, m_options(options)
, m_name(project.getName()) {}

void ProjectGeneralPage::create() {
    const auto tr = [&](const wxString& key) { return getContext().tr("project.settings." + key); };
    const auto row = [&](const wxString& key, const auto& addField) {
        Unowned<wxStaticText> label;
        hbox({ .alignment = SmartBoxSizer::Alignment::Center, .margin = false }, [&] {
            label = text(tr(key), { .expand = false });
            wxControl* field = addField();
            field->SetName(key);
            connect(label, field);
        });
        return label;
    };
    constexpr LayoutItemOptions fill { .proportion = 1, .expand = false };

    std::vector<wxStaticText*> labels;
    vbox(tr("project"), { .margin = false }, [&] {
        labels.push_back(row("name", [&] { return m_nameField = textField(m_name, fill); }));
        labels.push_back(row("mainFile", [&] {
            m_mainFile = choice(wxArrayString {}, fill);
            createMainFiles();
            return m_mainFile;
        }));
        labels.push_back(row("type", [&] {
            wxArrayString types; // by the value of `OutputType`
            types.Add(tr("executable"));
            types.Add(tr("staticLibrary"));
            types.Add(tr("dynamicLibrary"));
            const auto type = choice(types, fill);
            type->SetSelection(std::to_underlying(m_settings.type));
            type->Bind(wxEVT_CHOICE, [this](const wxCommandEvent& event) {
                m_settings.type = static_cast<BuildSettings::OutputType>(event.GetSelection());
                updateMainFile();
            });
            return type;
        }));
        const auto oneCall = checkBox(m_settings.oneCall, tr("oneCall"));
        oneCall->SetName("oneCall");
        oneCall->SetToolTip(tr("oneCallNote"));
    });
    if (&m_project == getContext().getWorkspaceManager().getProject()) { // is the one that runs
        vbox(tr("computer"), { .margin = false }, [&] {
            labels.push_back(row("parameters", [&] { return textField(m_options.parameters, fill); }));
        });
    }
    alignLabels(labels);
    updateMainFile();
    SetSizerAndFit(currentSizer());
}

void ProjectGeneralPage::createMainFiles() {
    m_mainFiles = m_project.getModules();
    const auto* chosen = m_project.getChosenMainFile();
    if (chosen != nullptr && std::ranges::find(m_mainFiles, chosen) == m_mainFiles.end()) {
        m_mainFiles.push_back(chosen); // has no use at the moment
    }
    m_mainFiles.insert(m_mainFiles.begin(), nullptr);
    for (const auto* file : m_mainFiles) {
        m_mainFile->Append(file != nullptr ? m_project.getRelativePath(*file) : wxString {});
    }
    m_mainFile->SetSelection(static_cast<int>(std::ranges::find(m_mainFiles, chosen) - m_mainFiles.begin()));
}

void ProjectGeneralPage::updateMainFile() {
    const auto& ctx = getContext();
    const bool isLibrary = m_settings.type == BuildSettings::OutputType::StaticLibrary;
    const auto* found = m_project.findMainFile(m_settings.type);
    const auto selection = m_mainFile->GetSelection();
    m_mainFile->SetString(
        0,
        found != nullptr ? wxString::Format(ctx.tr("project.settings.automaticFound"), m_project.getRelativePath(*found))
                         : ctx.tr(isLibrary ? "project.settings.automatic" : "project.settings.automaticAsk")
    );
    m_mainFile->SetSelection(selection); // changing the text of an entry can lose it
    m_mainFile->Enable(!isLibrary);      // has no main file
}

auto ProjectGeneralPage::validate() -> bool {
    m_name.Trim().Trim(false);
    if (!m_name.empty()) {
        return true;
    }
    selectTab();
    m_nameField->SetFocus();
    wxMessageBox(
        getContext().tr("project.settings.nameRequired"),
        getContext().tr("project.settings.title"),
        wxICON_WARNING | wxOK, this
    );
    return false;
}

void ProjectGeneralPage::apply() {
    m_project.setName(m_name);
    m_project.setMainFile(m_mainFiles[static_cast<std::size_t>(m_mainFile->GetSelection())]);
}

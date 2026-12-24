//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ProjectGeneralPage.hpp"
#include "SettingsText.hpp"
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
            m_type = choice(types, fill);
            m_type->Bind(wxEVT_CHOICE, [this](const wxCommandEvent& event) {
                m_settings.type = static_cast<BuildSettings::OutputType>(event.GetSelection());
                updateMainFile();
            });
            return m_type;
        }));
        labels.push_back(row("method", [&] {
            wxArrayString methods; // by the value of `Method`
            methods.Add(tr("methodSteps"));
            methods.Add(tr("methodOneCall"));
            methods.Add(tr("methodMainFile"));
            methods.Add(tr("methodMakefile"));
            const auto method = choice(methods, fill);
            method->SetSelection(std::to_underlying(m_settings.method));
            method->Bind(wxEVT_CHOICE, [this](const wxCommandEvent& event) {
                setMethod(static_cast<BuildSettings::Method>(event.GetSelection()));
            });
            return method;
        }));
        m_cmdline = checkBox(tr("cmdline"));
        m_cmdline->SetName("cmdline");
        m_cmdline->SetToolTip(tr("cmdlineNote"));
        m_cmdline->Bind(wxEVT_CHECKBOX, [this](const wxCommandEvent& event) {
            m_settings.useCmdline = event.IsChecked();
            updateMethod();
        });
        m_sourceOptions = text("", {}, wxID_ANY, wxST_ELLIPSIZE_END | wxST_NO_AUTORESIZE);
        m_sourceOptions->SetMinSize(wxSize(1, -1)); // many options must not make the dialog wider
        m_sourceOptions->SetName("sourceOptions");
    });
    if (getContext().getWorkspaceManager().hasOwnOptions(m_project)) { // can be run
        vbox(tr("computer"), { .margin = false }, [&] {
            labels.push_back(row("parameters", [&] { return textField(m_options.parameters, fill); }));
        });
    }
    alignLabels(labels);
    updateMethod();
    SetSizerAndFit(currentSizer());
}

void ProjectGeneralPage::setMethod(const BuildSettings::Method method) {
    m_settings.method = method;
    const auto hasMakeSettings = [](const BuildTarget& target) {
        const auto& own = target.settings;
        return !own.makefile.empty() || !own.makeArguments.empty() || !own.makeBuild.empty() || !own.makeRun.empty() || !own.makeClean.empty();
    };
    if (method == BuildSettings::Method::Makefile && std::ranges::none_of(m_settings.targets, hasMakeSettings)) {
        for (auto& target : m_settings.targets) {
            target.settings.makeArguments.emplace_back(kCompilerForMake); // most makefiles need it, and the user can remove it
        }
    }
    updateMethod();
}

void ProjectGeneralPage::updateMethod() {
    const auto* options = m_project.getSourceOptions(m_settings);
    m_cmdline->SetValue(m_settings.useCmdline && m_settings.isSingleCall());
    m_cmdline->Enable(m_settings.isSingleCall());
    m_type->SetSelection(std::to_underlying(options != nullptr ? options->type.value_or(m_settings.type) : m_settings.type));
    m_type->Enable(options == nullptr || !options->type);
    const auto shown = options != nullptr ? describeSourceOptions(getContext(), m_project) : wxString {};
    m_sourceOptions->SetLabelText(shown);
    m_sourceOptions->SetToolTip(shown);
    updateMainFile();
}

void ProjectGeneralPage::createMainFiles() {
    m_mainFiles = m_project.getMainFileChoices();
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
    const bool isUsed = Project::usesMainFile(m_settings);
    const auto* found = m_project.findMainFile(m_settings);
    const auto selection = m_mainFile->GetSelection();
    m_mainFile->SetString(
        0,
        found != nullptr ? wxString::Format(ctx.tr("project.settings.automaticFound"), m_project.getRelativePath(*found))
                         : ctx.tr(isUsed ? "project.settings.automaticAsk" : "project.settings.automatic")
    );
    m_mainFile->SetSelection(selection); // changing the text of an entry can lose it
    m_mainFile->Enable(isUsed);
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

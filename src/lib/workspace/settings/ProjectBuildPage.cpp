//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ProjectBuildPage.hpp"
#include "app/Context.hpp"
#include "config/ConfigManager.hpp"
#include "utils/PathConversions.hpp"
#include "workspace/Project.hpp"
using namespace fbide;

namespace {
/// Sizes in device-independent pixels.
constexpr int kLayerListWidth = 100;
constexpr int kFlagListWidth = 420;
constexpr int kFlagListHeight = 273;
constexpr int kListHeight = 64; ///< Of a field for a list, four lines.
} // namespace

ProjectBuildPage::ProjectBuildPage(Context& ctx, wxWindow* parent, const Project& project, BuildSettings& settings)
: Panel(ctx, wxID_ANY, parent)
, m_project(project)
, m_settings(settings) {}

auto ProjectBuildPage::tr(const wxString& key) const -> wxString {
    return getContext().tr("project.settings." + key);
}

// ---------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------

void ProjectBuildPage::create() {
    hbox({ .proportion = 1, .margin = false }, [&] {
        createLayerList();
        vbox({ .proportion = 1, .margin = false }, [&] {
            m_note = text(wxEmptyString);
            m_tabs = make_unowned<wxNotebook>(currentParent(), wxID_ANY);
            add(m_tabs, { .proportion = 1 });
            createCompilerTab();
            createFoldersTab();
            createLinkerTab();
            createOutputTab();
        });
    });
    loadLayer();
    SetSizerAndFit(currentSizer());
    updateVisibility(); // after the size is known, which has room for everything
}

void ProjectBuildPage::createLayerList() {
    wxArrayString names;
    names.Add(tr("layers.all"));
    for (const auto* platform : kBuildPlatformNames) {
        names.Add(tr(wxString("layers.") + platform));
    }
    for (const auto* profile : kBuildProfileNames) {
        names.Add(getContext().tr(wxString("project.profile.") + profile));
    }
    m_layers = make_unowned<wxListBox>(currentParent(), wxID_ANY, wxDefaultPosition, FromDIP(wxSize(kLayerListWidth, -1)), names, wxLB_SINGLE);
    m_layers->SetSelection(0);
    m_layers->Bind(wxEVT_LISTBOX, [this](const wxCommandEvent& event) {
        if (event.GetSelection() != wxNOT_FOUND) {
            storeLayer();
            m_layer = static_cast<std::size_t>(event.GetSelection());
            loadLayer();
        }
    });
    add(m_layers);
}

void ProjectBuildPage::createCompilerTab() {
    page(m_tabs, tr("compiler.title"), [&] {
        createFlagList();
        hbox({ .alignment = SmartBoxSizer::Alignment::Center, .margin = false }, [&] {
            const auto label = text(tr("compiler.others"), { .expand = false });
            m_otherFlags = textField({ .proportion = 1, .expand = false });
            m_otherFlags->SetName("compiler.others");
            m_otherFlags->Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent& event) {
                event.Skip();
                readOtherFlags();
            });
            connect(label, m_otherFlags);
        });
        listField("compiler.defines", { .control = nullptr, .value = &BuildLayer::defines });
    });
}

void ProjectBuildPage::createFlagList() {
    const auto list = make_unowned<wxScrolledWindow>(
        currentParent(), wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxTAB_TRAVERSAL | wxBORDER_THEME
    );
    list->SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_LISTBOX));
    list->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_LISTBOXTEXT));
    list->SetMinSize(FromDIP(wxSize(kFlagListWidth, kFlagListHeight)));
    add(list, { .proportion = 4 }); // the defines below it get 1

    const auto sizer = make_unowned<wxBoxSizer>(wxVERTICAL);
    const int gap = FromDIP(SmartBoxSizer::DEFAULT_SIZE);
    const auto addText = [&](const wxString& key) {
        const auto label = make_unowned<wxStaticText>(list, wxID_ANY, tr("flags." + key));
        sizer->Add(label, 0, wxLEFT | wxRIGHT | wxTOP, gap);
        return label;
    };
    const char* section = nullptr;
    for (std::size_t index = 0; index < kKnownFlags.size(); index++) {
        const auto& flag = kKnownFlags.at(index);
        if (section == nullptr || std::strcmp(section, flag.section) != 0) {
            if (section != nullptr) {
                sizer->AddSpacer(gap);
            }
            section = flag.section;
            const auto title = addText(section);
            title->SetFont(title->GetFont().Bold());
            if (index == 0) {
                addText("debuggingNote"); // these are the ones where it matters
            }
        }
        const auto box = make_unowned<wxCheckBox>(list, wxID_ANY, wxEmptyString);
        box->Bind(wxEVT_CHECKBOX, [this, index](const wxCommandEvent& event) {
            readOtherFlags();
            m_flags.tick(index, event.IsChecked());
            showFlags();
        });
        m_flagBoxes.at(index) = box;
        sizer->Add(box, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, gap);
    }
    sizer->AddSpacer(gap);
    list->SetSizer(sizer);
    list->SetScrollRate(0, FromDIP(10));
}

void ProjectBuildPage::createFoldersTab() {
    page(m_tabs, tr("folders.title"), [&] {
        listField("folders.includes", { .control = nullptr, .value = &BuildLayer::includes, .isFolders = true });
        listField("folders.libraryPaths", { .control = nullptr, .value = &BuildLayer::libraryPaths, .isFolders = true });
        text(tr("folders.note"));
    });
}

void ProjectBuildPage::createLinkerTab() {
    page(m_tabs, tr("linker.title"), [&] {
        listField("linker.libraries", { .control = nullptr, .value = &BuildLayer::libraries });
        const auto linker = textRow("linker.linkerFlags", { .control = nullptr, .value = &BuildLayer::linkerFlags });
        const auto assembler = textRow("linker.assemblerFlags", { .control = nullptr, .value = &BuildLayer::assemblerFlags });
        const auto compiler = textRow("linker.cFlags", { .control = nullptr, .value = &BuildLayer::cFlags });
        hbox({ .alignment = SmartBoxSizer::Alignment::Center, .margin = false }, [&] {
            m_subsystemLabel = text(tr("linker.subsystem"), { .expand = false });
            m_subsystem = choice(wxArrayString {}, { .proportion = 1, .expand = false });
            m_subsystem->SetName("linker.subsystem");
            connect(m_subsystemLabel, m_subsystem);
            // The other fields stay where they are on the pages of systems without it.
            for (auto* item : currentSizer()->GetChildren()) {
                item->SetFlag(item->GetFlag() | wxRESERVE_SPACE_EVEN_IF_HIDDEN);
            }
        });
        alignLabels({ linker, assembler, compiler, m_subsystemLabel });
    });
}

void ProjectBuildPage::createOutputTab() {
    page(m_tabs, tr("output.title"), [&] {
        const auto name = textRow("output.name", { .control = nullptr, .value = &BuildLayer::name, .unset = m_project.defaultOutputName() });
        m_outputName = m_texts.back().control;
        alignLabels({
            name,
            textRow("output.folder", { .control = nullptr, .value = &BuildLayer::output, .isFolder = true, .unset = tr("output.projectFolder") }),
            textRow("output.runDir", { .control = nullptr, .value = &BuildLayer::runDir, .isFolder = true, .unset = tr("output.programFolder") }),
        });
        text(tr("output.note"));
        m_libraryOnly = listField("output.publicIncludes", { .control = nullptr, .value = &BuildLayer::publicIncludes, .isFolders = true });
        std::ranges::copy(
            listField("output.publicDefines", { .control = nullptr, .value = &BuildLayer::publicDefines }),
            std::back_inserter(m_libraryOnly)
        );
    });
}

auto ProjectBuildPage::textRow(const wxString& key, TextField field) -> Unowned<wxStaticText> {
    Unowned<wxStaticText> label;
    hbox({ .alignment = SmartBoxSizer::Alignment::Center, .margin = false }, [&] {
        label = text(tr(key), { .expand = false });
        field.control = textField({ .proportion = 1, .expand = false });
        field.control->SetName(key);
        connect(label, field.control);
        if (field.isFolder) {
            button("...", { .expand = false })->Bind(wxEVT_BUTTON, [this, control = field.control](wxCommandEvent&) {
                if (const auto folder = askFolder(); !folder.empty()) {
                    control->SetValue(folder);
                }
            });
        }
    });
    m_texts.push_back(std::move(field));
    return label;
}

auto ProjectBuildPage::listField(const wxString& key, ListField field) -> std::vector<wxWindow*> {
    std::vector<wxWindow*> windows;
    const auto label = text(tr(key));
    windows.push_back(label);
    hbox({ .proportion = 1, .margin = false }, [&] {
        field.control = textField({ .proportion = 1 }, wxID_ANY, wxTE_MULTILINE);
        field.control->SetName(key);
        field.control->SetMinSize(FromDIP(wxSize(-1, kListHeight)));
#ifdef __WXOSX__
        field.control->OSXDisableAllSmartSubstitutions(); // the compiler needs straight quotes
#endif
        connect(label, field.control);
        windows.push_back(field.control);
        if (field.isFolders) {
            const auto adder = button(tr("folders.add"), { .expand = false });
            adder->Bind(wxEVT_BUTTON, [this, control = field.control](wxCommandEvent&) {
                if (const auto folder = askFolder(); !folder.empty()) {
                    auto folders = splitLines(control->GetValue());
                    folders.push_back(folder);
                    control->SetValue(joinLines(folders));
                }
            });
            windows.push_back(adder);
        }
    });
    m_lists.push_back(field);
    return windows;
}

auto ProjectBuildPage::askFolder() -> wxString {
    const auto& root = m_project.getRoot()->path;
    wxDirDialog dlg(this, tr("folders.choose"), toWxString(root), wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
    return dlg.ShowModal() == wxID_OK ? relativeFolder(root, toFsPath(dlg.GetPath())) : wxString {};
}

void ProjectBuildPage::updateVisibility() {
    const bool isPlatform = m_layer > 0 && m_layer <= kBuildPlatformNames.size();
    const bool hasSubsystem = !isPlatform || &layerAt(m_layer) == &m_settings.platforms.at(std::to_underlying(BuildPlatform::Windows));
    m_subsystemLabel->Show(hasSubsystem);
    m_subsystem->Show(hasSubsystem);
    for (auto* window : m_libraryOnly) {
        window->Show(m_settings.type != BuildSettings::OutputType::Executable);
    }
    for (auto* tab : m_tabs->GetChildren()) {
        tab->Layout();
    }
}

// ---------------------------------------------------------------------------
// Layers
// ---------------------------------------------------------------------------

auto ProjectBuildPage::layerAt(std::size_t index) const -> BuildLayer& {
    if (index == 0) {
        return m_settings.all;
    }
    index--;
    if (index < m_settings.platforms.size()) {
        return m_settings.platforms.at(index);
    }
    return m_settings.profiles.at(index - m_settings.platforms.size());
}

void ProjectBuildPage::loadLayer() {
    const auto& layer = layerAt(m_layer);
    const auto& all = m_settings.all;
    const bool isAll = m_layer == 0;
    m_note->SetLabel(tr(isAll ? "layers.allNote" : "layers.otherNote"));

    m_flags = splitFlags(layer.flags);
    const auto flagsOfAll = splitFlags(all.flags);
    for (std::size_t index = 0; index < kKnownFlags.size(); index++) {
        const auto& flag = kKnownFlags.at(index);
        auto label = tr(wxString("flags.") + flag.key) + " [" + flag.flag + "]";
        if (!isAll && flagsOfAll.ticked.at(index)) {
            label += ", " + tr("compiler.onInAll");
        }
        m_flagBoxes.at(index)->SetLabel(label);
    }
    showFlags();

    for (const auto& field : m_texts) {
        if (field.unset) {
            field.control->SetHint(isAll || (all.*field.value).empty() ? *field.unset : all.*field.value);
        }
        field.control->ChangeValue(layer.*field.value);
    }
    for (const auto& field : m_lists) {
        field.control->ChangeValue(joinLines(layer.*field.value));
    }

    // The first entry leaves it unset.
    wxArrayString subsystems;
    subsystems.Add(tr("linker.console"));
    subsystems.Add(tr("linker.gui"));
    subsystems.Insert(
        isAll           ? tr("linker.asConfiguration")
        : all.subsystem ? wxString::Format(tr("linker.asAllWith"), subsystems[std::to_underlying(*all.subsystem)])
                        : tr("linker.asAll"),
        0
    );
    m_subsystem->Set(subsystems);
    m_subsystem->SetSelection(layer.subsystem ? std::to_underlying(*layer.subsystem) + 1 : 0);
    updateVisibility();
}

void ProjectBuildPage::storeLayer() {
    auto& layer = layerAt(m_layer);
    readOtherFlags();
    layer.flags = joinFlags(layer.flags, m_flags);
    for (const auto& field : m_texts) {
        if (const auto value = field.control->GetValue(); value != layer.*field.value) {
            layer.*field.value = field.isFolder ? cleanFolder(value) : value.Strip(wxString::both);
        }
    }
    for (const auto& field : m_lists) {
        if (const auto value = field.control->GetValue(); value != joinLines(layer.*field.value)) {
            layer.*field.value = splitLines(value);
            if (field.isFolders) {
                std::ranges::transform(layer.*field.value, (layer.*field.value).begin(), cleanFolder);
            }
        }
    }
    const auto subsystem = m_subsystem->GetSelection();
    layer.subsystem = subsystem > 0 ? std::optional { static_cast<BuildLayer::Subsystem>(subsystem - 1) } : std::nullopt;
}

void ProjectBuildPage::showFlags() {
    for (std::size_t index = 0; index < kKnownFlags.size(); index++) {
        m_flagBoxes.at(index)->SetValue(m_flags.ticked.at(index));
    }
    m_otherFlags->ChangeValue(m_flags.others);
}

void ProjectBuildPage::readOtherFlags() {
    if (const auto text = m_otherFlags->GetValue(); text != m_flags.others) {
        m_flags.setOthers(text);
        showFlags();
    }
}

void ProjectBuildPage::goTo(const std::size_t layer, const Tab tab) {
    selectTab();
    m_layer = layer;
    m_layers->SetSelection(static_cast<int>(layer));
    m_tabs->SetSelection(std::to_underlying(tab));
    loadLayer();
}

auto ProjectBuildPage::validate() -> bool {
    storeLayer();
    const auto reject = [&](const std::size_t layer, const Tab tab, wxTextCtrl* field, const wxString& message) {
        goTo(layer, tab);
        field->SetFocus();
        wxMessageBox(message, tr("title"), wxICON_WARNING | wxOK, this);
        return false;
    };
    for (std::size_t index = 0; index < m_layers->GetCount(); index++) {
        const auto& layer = layerAt(index);
        if (const auto problem = describeRefusedFlag(layer.flags, getContext().getConfigManager().locale()); !problem.empty()) {
            return reject(index, Tab::Compiler, m_otherFlags, problem);
        }
        if (!isValidOutputName(layer.name)) {
            return reject(index, Tab::Output, m_outputName, wxString::Format(tr("output.invalidName"), layer.name));
        }
    }
    return true;
}

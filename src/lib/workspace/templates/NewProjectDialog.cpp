//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "NewProjectDialog.hpp"
#include <wx/artprov.h>
#include <wx/dirdlg.h>
#include <wx/iconbndl.h>
#include <wx/listctrl.h>
#include <wx/simplebook.h>
#include "app/Context.hpp"
#include "config/ConfigManager.hpp"
#include "config/Value.hpp"
#include "document/DocumentPath.hpp"
#include "workspace/Project.hpp"
#include "workspace/settings/SettingsText.hpp"
#ifdef __WXMSW__
#include <wx/msw/wrapcctl.h>
#endif
using namespace fbide;
namespace fs = std::filesystem;

namespace {
constexpr int kListWidth = 480;
constexpr int kListHeight = 236;
constexpr int kIconSize = 48;
#ifdef __WXMSW__
constexpr int kIconSpacing = 116; ///< Both ways.
#endif
constexpr int kMargin = 10;
constexpr int kGap = 6;
constexpr std::size_t kMaxFilesShown = 10;

/// Where the user has created projects.
constexpr auto kLocationKey = "paths.projects";

/// The texts for the methods in `[project/settings]`, by the value of `Method`.
constexpr std::array kMethodTexts { "methodSteps", "methodOneCall", "methodMainFile", "methodMakefile" };

/// `bitmap` with some space above and below, as lists have hardly any there.
auto addPadding(const wxBitmap& bitmap) -> wxBitmap {
    auto image = bitmap.ConvertToImage();
    if (!image.HasAlpha()) {
        image.InitAlpha();
    }
    const int padding = image.GetHeight() / 8;
    wxImage padded(image.GetWidth(), image.GetHeight() + (2 * padding));
    padded.SetAlpha();
    std::ranges::fill_n(padded.GetAlpha(), static_cast<std::ptrdiff_t>(padded.GetWidth()) * padded.GetHeight(), wxALPHA_TRANSPARENT);
    padded.Paste(image, 0, padding);
    return padded;
}

auto loadIcon(const ProjectTemplate& source) -> wxBitmapBundle {
    const wxLogNull quiet; // it is only an icon
    auto icon = wxArtProvider::GetBitmapBundle(wxART_NORMAL_FILE, wxART_OTHER, wxSize(kIconSize, kIconSize));
    const auto file = source.getIconFile();
    if (std::error_code ec; fs::exists(file, ec)) {
        if (const wxIconBundle icons(toWxString(file), wxBITMAP_TYPE_ICO); !icons.IsEmpty()) {
            icon = wxBitmapBundle::FromIconBundle(icons);
        }
    }
    // The first one is the size on a display that isn't scaled.
    wxVector<wxBitmap> bitmaps;
    for (const int size : { kIconSize, kIconSize * 3 / 2, kIconSize * 2 }) {
        bitmaps.push_back(addPadding(icon.GetBitmap(wxSize(size, size))));
    }
    return wxBitmapBundle::FromBitmaps(bitmaps);
}

/// A name for a project that has no folder in `location` yet.
auto findFreeName(const fs::path& location) -> wxString {
    const wxString base = "untitled";
    std::error_code ec;
    auto name = base;
    for (int number = 2; fs::exists(location / toFsPath(name), ec); number++) {
        name = base + wxString::Format("%d", number);
    }
    return name;
}
} // namespace

NewProjectDialog::NewProjectDialog(wxWindow* parent, Context& ctx, const Project* user, const Purpose purpose)
: wxDialog(parent, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
, m_ctx(ctx)
, m_user(user)
, m_purpose(purpose)
, m_isDependency(purpose == Purpose::Dependency)
, m_templates(ProjectTemplate::loadAll(ctx.getConfigManager())) {
    assert((user != nullptr || !m_isDependency) && "a dependency of no project");
    SetTitle(m_isDependency ? wxString::Format(tr("titleFor"), user->getName()) : tr("title"));

    // One that another project uses is usually next to it.
    fs::path location = m_isDependency ? user->getRoot()->path.parent_path() : toFsPath(ctx.getConfigManager().config().get_or(kLocationKey, ""));
    if (std::error_code ec; location.empty() || !fs::is_directory(location, ec)) {
        location = toFsPath(wxStandardPaths::Get().GetDocumentsDir());
    }
    m_location = toWxString(location);
    m_name = findFreeName(location);
}

NewProjectDialog::~NewProjectDialog() = default;

auto NewProjectDialog::tr(const wxString& key) const -> wxString {
    return m_ctx.tr("project.new." + key);
}

auto NewProjectDialog::getName(const ProjectTemplate& source) const -> wxString {
    // The user may have one with the same id.
    const bool isBundled = underPath(source.folder, m_ctx.getConfigManager().getIdeDir());
    const auto translated = isBundled ? m_ctx.tr("project.templates." + source.id) : wxString {};
    return translated.empty() ? source.name : translated;
}

void NewProjectDialog::create() {
    m_book = make_unowned<wxSimplebook>(this, wxID_ANY);
    createList();
    m_book->AddPage(m_list, {});
    m_details = make_unowned<wxPanel>(m_book, wxID_ANY);
    m_book->AddPage(m_details, {});

    const auto sizer = make_unowned<wxBoxSizer>(wxVERTICAL);
    sizer->Add(m_book, 1, wxEXPAND | wxALL, FromDIP(kMargin));
    createButtons(sizer);
    SetSizerAndFit(sizer);
    CentreOnParent();
    showTemplates();
}

void NewProjectDialog::createList() {
    m_list = make_unowned<wxListView>(
        m_book, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(kListWidth, kListHeight)), wxLC_ICON | wxLC_SINGLE_SEL | wxLC_AUTOARRANGE
    );
    m_list->SetName("newProject.templates");
    wxVector<wxBitmapBundle> icons;
    for (const auto& source : m_templates) {
        icons.push_back(loadIcon(source));
    }
    m_list->SetNormalImages(icons);
#ifdef __WXMSW__
    // By default there is no room for longer names, such as "Konsolenprogramm".
    const auto spacing = FromDIP(wxSize(kIconSpacing, kIconSpacing));
    ::SendMessage(m_list->GetHWND(), LVM_SETICONSPACING, 0, MAKELPARAM(spacing.x, spacing.y));
#endif
    for (int index = 0; const auto& source : m_templates) {
        m_list->InsertItem(index, getName(source), index);
        index++;
    }
    m_list->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent&) { updateButtons(); });
    m_list->Bind(wxEVT_LIST_ITEM_DESELECTED, [this](wxListEvent&) { updateButtons(); });
    m_list->Bind(wxEVT_LIST_ITEM_ACTIVATED, [this](wxListEvent&) { showDetails(); });
}

void NewProjectDialog::createButtons(wxSizer* sizer) {
    const auto row = make_unowned<wxBoxSizer>(wxHORIZONTAL);
    m_back = make_unowned<wxButton>(this, wxID_BACKWARD, tr("back"));
    m_back->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showTemplates(); });
    m_next = make_unowned<wxButton>(this, wxID_OK, tr("next"));
    m_next->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (m_book->GetSelection() == 0) {
            showDetails();
        } else {
            finish();
        }
    });
    m_next->SetDefault();
    const auto cancel = make_unowned<wxButton>(this, wxID_CANCEL, m_ctx.tr("common.cancel"));
    row->Add(m_back);
    row->Add(m_next);
    row->Add(cancel, 0, wxLEFT, FromDIP(kGap));
    sizer->Add(row, 0, wxALIGN_RIGHT | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(kMargin));
}

void NewProjectDialog::showTemplates() {
    if (m_list->GetFirstSelected() == wxNOT_FOUND && !m_templates.empty()) {
        const auto type = m_isDependency ? BuildSettings::OutputType::StaticLibrary : BuildSettings::OutputType::Executable;
        const auto found = std::ranges::find(m_templates, type, [](const ProjectTemplate& source) { return source.settings.type; });
        const auto index = found != m_templates.end() ? found - m_templates.begin() : 0;
        m_list->Select(index);
        m_list->Focus(index);
    }
    m_book->SetSelection(0);
    m_back->Disable();
    m_next->SetLabelText(tr("next"));
    updateButtons();
    m_list->SetFocus();
}

void NewProjectDialog::showDetails() {
    const auto& source = m_templates.at(static_cast<std::size_t>(m_list->GetFirstSelected()));
    if (m_nameField == nullptr || !samePath(m_project.source.folder, source.folder)) {
        m_project.source = source;
        m_project.method = source.settings.method;
        createDetails();
    }
    m_book->SetSelection(1);
    m_back->Enable();
    m_next->SetLabelText(tr("create"));
    updateButtons();
    m_nameField->SetFocus();
    m_nameField->SelectAll();
}

void NewProjectDialog::createDetails() {
    const wxWindowUpdateLocker freeze(m_details);
    m_details->DestroyChildren();
    m_values.clear();

    const auto form = make_unowned<wxFlexGridSizer>(2, FromDIP(wxSize(kGap, kGap)));
    form->AddGrowableCol(1);
    m_nameField = createTextField("name", m_name);
    addRow(form, tr("name"), m_nameField);
    addFolderRow(form, tr("location"), "location", m_location);
    const auto hasFolder = make_unowned<wxCheckBox>(m_details, wxID_ANY, tr("createFolder"));
    hasFolder->SetName("newProject.createFolder");
    hasFolder->SetValue(m_hasFolder);
    hasFolder->Bind(wxEVT_CHECKBOX, [this](const wxCommandEvent& event) { m_hasFolder = event.IsChecked(); });
    addRow(form, {}, hasFolder);

    if (const auto& methods = m_project.source.methods; methods.size() > 1) {
        const auto method = make_unowned<wxChoice>(m_details, wxID_ANY);
        method->SetName("newProject.method");
        for (const auto each : methods) {
            method->Append(m_ctx.tr(wxString("project.settings.") + kMethodTexts.at(std::to_underlying(each))));
        }
        method->SetSelection(static_cast<int>(std::ranges::find(methods, m_project.method) - methods.begin()));
        method->Bind(wxEVT_CHOICE, [this](const wxCommandEvent& event) {
            m_project.method = m_project.source.methods.at(static_cast<std::size_t>(event.GetSelection()));
        });
        addRow(form, m_ctx.tr("project.settings.method"), method);
    }
    for (const auto& option : m_project.source.options) {
        addOption(form, option);
    }
    if (m_user != nullptr && !m_isDependency) {
        const auto isUsed = make_unowned<wxCheckBox>(m_details, wxID_ANY, wxString::Format(tr("useIt"), m_user->getName()));
        isUsed->SetName("newProject.useIt");
        isUsed->SetValue(m_purpose == Purpose::Dependency);
        isUsed->Bind(wxEVT_CHECKBOX, [this](const wxCommandEvent& event) {
            m_purpose = event.IsChecked() ? Purpose::Dependency : Purpose::Open;
        });
        addRow(form, {}, isUsed);
    }
    m_details->SetSizer(form);

    // A template may ask for more than there is room for.
    m_book->SetMinSize(m_book->GetBestSize());
    if (const auto size = GetSizer()->ComputeFittingWindowSize(this); size.y > GetSize().y) {
        SetSize(-1, size.y);
    }
    Layout();
    m_details->Layout(); // it has usually the same size as before, and then nothing else does it
}

void NewProjectDialog::addRow(wxFlexGridSizer* form, const wxString& label, wxWindow* field, wxWindow* button) {
    if (label.empty()) {
        form->AddSpacer(0);
    } else {
        // In front of the field, for screen readers.
        const auto text = make_unowned<wxStaticText>(m_details, wxID_ANY, label);
        text->MoveBeforeInTabOrder(field);
        form->Add(text, 0, wxALIGN_CENTRE_VERTICAL);
    }
    if (button == nullptr) {
        form->Add(field, 0, wxEXPAND);
        return;
    }
    const auto row = make_unowned<wxBoxSizer>(wxHORIZONTAL);
    row->Add(field, 1, wxALIGN_CENTRE_VERTICAL);
    row->Add(button, 0, wxALIGN_CENTRE_VERTICAL | wxLEFT, FromDIP(kGap / 2));
    form->Add(row, 0, wxEXPAND);
}

auto NewProjectDialog::createTextField(const wxString& name, wxString& value) -> wxTextCtrl* {
    const auto field = make_unowned<wxTextCtrl>(m_details, wxID_ANY, value);
    field->SetName("newProject." + name);
    field->Bind(wxEVT_TEXT, [this, &value](const wxCommandEvent& event) {
        value = event.GetString();
        updateButtons();
    });
    return field;
}

void NewProjectDialog::addFolderRow(wxFlexGridSizer* form, const wxString& label, const wxString& name, wxString& value) {
    auto* field = createTextField(name, value);
    const auto browse = make_unowned<wxBitmapButton>(m_details, wxID_ANY, wxArtProvider::GetBitmapBundle(wxART_FOLDER_OPEN, wxART_BUTTON));
    browse->SetName("newProject." + name + ".browse");
    browse->SetToolTip(tr("browse"));
    browse->Bind(wxEVT_BUTTON, [this, field](wxCommandEvent&) {
        wxDirDialog dlg(this, tr("browse"), cleanFolder(field->GetValue()));
        if (dlg.ShowModal() == wxID_OK) {
            field->SetValue(dlg.GetPath());
        }
    });
    addRow(form, label, field, browse);
}

void NewProjectDialog::addOption(wxFlexGridSizer* form, const ProjectTemplate::Option& option) {
    using Type = ProjectTemplate::Option::Type;
    const auto name = "option." + option.key;
    const auto label = option.label + ":";
    auto& value = m_values[option.key]; // stays where it is when others are added
    value = option.value;
    switch (option.type) {
    case Type::Text:
        addRow(form, label, createTextField(name, value));
        break;
    case Type::Folder:
        addFolderRow(form, label, name, value);
        break;
    case Type::Choice: {
        const auto choice = make_unowned<wxChoice>(m_details, wxID_ANY);
        choice->SetName("newProject." + name);
        for (const auto& each : option.choices) {
            choice->Append(each);
        }
        choice->SetStringSelection(value);
        choice->Bind(wxEVT_CHOICE, [&value](const wxCommandEvent& event) { value = event.GetString(); });
        addRow(form, label, choice);
        break;
    }
    }
}

void NewProjectDialog::updateButtons() {
    if (m_book->GetSelection() == 0) {
        m_next->Enable(m_list->GetFirstSelected() != wxNOT_FOUND);
        return;
    }
    const auto isEmpty = [](const wxString& text) { return text.Strip(wxString::both).empty(); };
    const bool isMissing = isEmpty(m_name) || isEmpty(m_location) || std::ranges::any_of(m_project.source.options, [&](const auto& option) {
        return option.isRequired && isEmpty(m_values.at(option.key));
    });
    m_next->Enable(!isMissing);
}

void NewProjectDialog::updateProject() {
    m_project.name = m_name.Strip(wxString::both);
    m_project.folder = toFsPath(cleanFolder(m_location)).make_preferred();
    if (m_hasFolder) {
        m_project.folder /= toFsPath(m_project.name);
    }
    m_project.values = m_values;
    for (const auto& option : m_project.source.options) {
        // Like every path in a project: relative to its root, if possible.
        if (auto& value = m_project.values[option.key]; option.type == ProjectTemplate::Option::Type::Folder && !value.empty()) {
            value = cleanFolder(value);
            if (toFsPath(value).is_absolute()) {
                value = relativeFolder(m_project.folder, toFsPath(value));
            }
        }
    }
}

void NewProjectDialog::finish() {
    if (!isValidFileName(m_name.Strip(wxString::both))) {
        showProblem(tr("invalidName"));
        return;
    }
    updateProject();
    if (!m_project.folder.is_absolute()) {
        showProblem(tr("invalidLocation"));
        return;
    }
    if (const auto existing = m_project.findExisting(); !existing.empty()) {
        auto message = tr("exists") + "\n";
        for (const auto& file : existing | std::views::take(kMaxFilesShown)) {
            message += "\n" + toWxString(file);
        }
        showProblem(message + (existing.size() > kMaxFilesShown ? "\n..." : ""));
        return;
    }
    if (m_hasFolder && !m_isDependency) {
        auto& config = m_ctx.getConfigManager();
        config.config()["paths"]["projects"] = toWxString(m_project.folder.parent_path());
        config.save(ConfigManager::Category::Config);
    }
    EndModal(wxID_OK);
}

void NewProjectDialog::showProblem(const wxString& message) {
    wxMessageBox(message, GetTitle(), wxICON_WARNING | wxOK, this);
}

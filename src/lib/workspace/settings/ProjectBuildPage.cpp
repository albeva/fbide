//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ProjectBuildPage.hpp"
#include "SettingsText.hpp"
#include "app/Context.hpp"
#include "compiler/CompilerConfigCatalog.hpp"
#include "compiler/CompilerManager.hpp"
#include "config/ConfigManager.hpp"
#include "utils/PathConversions.hpp"
#include "workspace/Project.hpp"
#include "workspace/WorkspaceManager.hpp"
using namespace fbide;

namespace {
constexpr int kTargetListWidth = 120;
constexpr int kNameWidth = 120;
constexpr int kConfigurationWidth = 160; ///< At least. The names of configurations can be long.
constexpr int kFlagListWidth = 380;
constexpr int kNoteWidth = 440; ///< Of a text that would make the dialog wider.
constexpr int kFlagListHeight = 190;
constexpr int kListHeight = 50; ///< Of a field for a list, three lines.

/// Grey `text` that can still be read on `back`. The system's colour for disabled text
/// is too weak for that, above all on a dark background.
auto greyOf(const wxSystemColour text, const wxSystemColour back) -> wxColour {
    const auto front = wxSystemSettings::GetColour(text);
    const auto behind = wxSystemSettings::GetColour(back);
    const auto blend = [](const unsigned char fg, const unsigned char bg) { return wxColour::AlphaBlend(fg, bg, 0.6); };
    return { blend(front.Red(), behind.Red()), blend(front.Green(), behind.Green()), blend(front.Blue(), behind.Blue()) };
}

/// Set the font, but only when it is another one, as that draws the window again.
void setBold(wxWindow* window, const bool bold) {
    const auto font = window->GetFont();
    if ((font.GetNumericWeight() >= wxFONTWEIGHT_BOLD) != bold) {
        window->SetFont(bold ? font.Bold() : font.GetBaseFont());
    }
}

auto trimmed(const wxString& text) -> wxString {
    return text.Strip(wxString::both);
}

/// The place of `value` in `entries`. It isn't there when it is the same as in *Default*,
/// which the first entry has.
template<typename T>
auto indexOrFirst(const std::vector<T>& entries, const T& value) -> int {
    const auto found = std::ranges::find(entries, value);
    return found != entries.end() ? static_cast<int>(found - entries.begin()) : 0;
}
} // namespace

ProjectBuildPage::ProjectBuildPage(Context& ctx, wxWindow* parent, const Project& project, BuildSettings& settings, ProjectOptions& options)
: Panel(ctx, wxID_ANY, parent)
, m_project(project)
, m_settings(settings)
, m_options(options) {}

auto ProjectBuildPage::tr(const wxString& key) const -> wxString {
    return getContext().tr("project.settings." + key);
}

// ---------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------

void ProjectBuildPage::create() {
    hbox({ .proportion = 1, .margin = false }, [&] {
        createTargetList();
        vbox({ .proportion = 1, .margin = false }, [&] {
            createNameRow();
            m_tabs = make_unowned<wxNotebook>(currentParent(), wxID_ANY);
            add(m_tabs, { .proportion = 1 });
            createMakefileTab();
            createCompilerTab();
            createFoldersTab();
            createLinkerTab();
            createOutputTab();
            createCommandsTab();
        });
    });
    SetSizerAndFit(currentSizer()); // while everything is visible, so there is room for it

    // Open with the target that is built, as it is the one to look at most likely.
    const auto& targets = m_settings.targets;
    const auto chosen = std::ranges::find(targets, m_options.target, &BuildTarget::id);
    select(chosen != targets.end() ? static_cast<std::size_t>(chosen - targets.begin()) + 1 : 0);
}

void ProjectBuildPage::createTargetList() {
    vbox({ .margin = false }, [&] {
        wxArrayString names;
        names.Add(tr("targets.default"));
        for (const auto& target : m_settings.targets) {
            names.Add(target.name);
        }
        m_targets = make_unowned<wxListBox>(currentParent(), wxID_ANY, wxDefaultPosition, FromDIP(wxSize(kTargetListWidth, -1)), names, wxLB_SINGLE);
        m_targets->Bind(wxEVT_LISTBOX, [this](const wxCommandEvent& event) {
            if (event.GetSelection() != wxNOT_FOUND) {
                readOtherFlags();
                select(static_cast<std::size_t>(event.GetSelection()));
            }
        });
        add(m_targets, { .proportion = 1 });

        hbox({ .margin = false }, [&] {
            const auto addButton = [&](const wxArtID& art, const wxString& key, const auto& onClick) {
                const auto button = iconButton(art, tr("targets." + key));
                button->SetName("targets." + key);
                button->Bind(wxEVT_BUTTON, [this, onClick](wxCommandEvent&) {
                    readOtherFlags();
                    onClick();
                });
                return button;
            };
            addButton(wxART_NEW, "add", [this] { addTarget(); });
            addButton(wxART_COPY, "copy", [this] { copyTarget(); });
            m_removeButton = addButton(wxART_DELETE, "remove", [this] { removeTarget(); });
            m_upButton = addButton(wxART_GO_UP, "moveUp", [this] { moveTarget(-1); });
            m_downButton = addButton(wxART_GO_DOWN, "moveDown", [this] { moveTarget(1); });
        });
    });
}

void ProjectBuildPage::createNameRow() {
    hbox({ .alignment = SmartBoxSizer::Alignment::Center, .margin = false }, [&] {
        const auto label = text(tr("targets.name"), { .expand = false });
        m_name = textField({ .expand = false });
        m_name->SetName("targets.name");
        m_name->SetMinSize(FromDIP(wxSize(kNameWidth, -1)));
        m_name->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { renameTarget(); });
        connect(label, m_name);
        m_note = text(tr("targets.defaultNote"), { .expand = false });
    });
}

void ProjectBuildPage::addTab(const Tab tab, const wxString& key, const std::function<void()>& createFields) {
    const auto title = tr(key + ".title");
    page(m_tabs, title, createFields);
    m_pages.at(std::to_underlying(tab)) = { .window = m_tabs->GetPage(m_tabs->GetPageCount() - 1), .title = title };
}

void ProjectBuildPage::createMakefileTab() {
    addTab(Tab::Makefile, "make", [&] {
        const auto file = textRow("make.makefile", { .value = &TargetSettings::makefile, .isFile = true, .unset = tr("make.foundByMake") });
        const auto build = textRow("make.build", { .value = &TargetSettings::makeBuild, .unset = tr("make.firstRule") });
        const auto run = textRow("make.run", { .value = &TargetSettings::makeRun, .unset = tr("make.noRunRule") });
        const auto clean = textRow("make.clean", { .value = &TargetSettings::makeClean, .unset = kDefaultCleanRule });
        alignLabels({ file, build, run, clean });
        listField("make.arguments", { .value = &TargetSettings::makeArguments });
        text(tr("make.note"))->Wrap(FromDIP(kNoteWidth));
    });
}

void ProjectBuildPage::createCompilerTab() {
    addTab(Tab::Compiler, "compiler", [&] {
        if (getContext().getWorkspaceManager().hasOwnOptions(m_project)) { // the others are built with that of their user
            m_configurationLabel = row("compiler.configuration", [&] {
                m_configuration = choice(wxArrayString {}, { .proportion = 1, .expand = false });
                m_configuration->SetMinSize(FromDIP(wxSize(kConfigurationWidth, -1)));
                m_configuration->SetToolTip(tr("compiler.configurationNote"));
                m_configuration->Bind(wxEVT_CHOICE, [this](const wxCommandEvent& event) {
                    const auto& slug = m_configurations[static_cast<std::size_t>(event.GetSelection())];
                    m_options.setConfiguration(selectedId(), slug);
                    mark(m_configurationLabel, !slug.empty());
                });
                return m_configuration;
            });
            alignLabels({ m_configurationLabel });
        }
        createFlagList();
        m_otherFlagsLabel = row("compiler.others", [&] {
            m_otherFlags = textField({ .proportion = 1, .expand = false });
            m_otherFlags->Bind(wxEVT_TEXT, [this](const wxCommandEvent& event) { mark(m_otherFlagsLabel, !event.GetString().empty()); });
            m_otherFlags->Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent& event) {
                event.Skip();
                readOtherFlags();
            });
            return m_otherFlags;
        });
        alignLabels({ m_otherFlagsLabel });
        listField("compiler.defines", { .value = &TargetSettings::defines }, 0); // a larger dialog shows more flags
        m_compilerOnly.insert(m_compilerOnly.end(), { m_otherFlags, m_lists.back().control });
    });
}

void ProjectBuildPage::createFlagList() {
    const auto list = make_unowned<wxScrolledWindow>(
        currentParent(), wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxTAB_TRAVERSAL | wxBORDER_THEME
    );
    list->SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_LISTBOX));
    list->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_LISTBOXTEXT));
    list->SetMinSize(FromDIP(wxSize(kFlagListWidth, kFlagListHeight)));
    add(list, { .proportion = 1 });
    m_compilerOnly.push_back(list);

    const auto sizer = make_unowned<wxBoxSizer>(wxVERTICAL);
    const int gap = FromDIP(SmartBoxSizer::DEFAULT_SIZE);
    const char* section = nullptr;
    for (std::size_t index = 0; index < kKnownFlags.size(); index++) {
        const auto& flag = kKnownFlags.at(index);
        if (section == nullptr || std::strcmp(section, flag.section) != 0) {
            if (section != nullptr) {
                sizer->AddSpacer(gap);
            }
            section = flag.section;
            const auto title = make_unowned<wxStaticText>(list, wxID_ANY, tr(wxString("flags.") + section));
            title->SetFont(title->GetFont().Bold());
            sizer->Add(title, 0, wxLEFT | wxRIGHT | wxTOP, gap);
        }
        const auto label = tr(wxString("flags.") + flag.key) + " [" + flag.flag + "]";
        const auto box = make_unowned<wxCheckBox>(list, wxID_ANY, label);
        box->Bind(wxEVT_CHECKBOX, [this, index](const wxCommandEvent& event) {
            readOtherFlags();
            auto& own = selected();
            changeFlag(isDefault() ? wxString {} : m_settings.defaults.flags, own.flags, own.flagsOff, index, event.IsChecked());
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
    addTab(Tab::Folders, "folders", [&] {
        listField("folders.includes", { .value = &TargetSettings::includes, .isFolders = true });
        listField("folders.libraryPaths", { .value = &TargetSettings::libraryPaths, .isFolders = true });
        text(tr("folders.note"))->Wrap(FromDIP(kNoteWidth));
    });
}

void ProjectBuildPage::createLinkerTab() {
    addTab(Tab::Linker, "linker", [&] {
        listField("linker.libraries", { .value = &TargetSettings::libraries });
        const auto linker = textRow("linker.linkerFlags", { .value = &TargetSettings::linkerFlags });
        const auto assembler = textRow("linker.assemblerFlags", { .value = &TargetSettings::assemblerFlags });
        const auto compiler = textRow("linker.cFlags", { .value = &TargetSettings::cFlags });
        m_subsystemLabel = row("linker.subsystem", [&] {
            m_subsystem = choice(wxArrayString {}, { .proportion = 1, .expand = false });
            m_subsystem->Bind(wxEVT_CHOICE, [this](const wxCommandEvent& event) {
                selected().subsystem = m_subsystems[static_cast<std::size_t>(event.GetSelection())];
                mark(m_subsystemLabel, selected().subsystem.has_value());
            });
            return m_subsystem;
        });
        alignLabels({ linker, assembler, compiler, m_subsystemLabel });
    });
}

void ProjectBuildPage::createOutputTab() {
    addTab(Tab::Output, "output", [&] {
        const auto name = textRow("output.name", { .value = &TargetSettings::name, .unset = m_project.defaultOutputName() });
        m_outputName = m_texts.back().control;
        const auto folder = textRow("output.folder", { .value = &TargetSettings::output, .isFolder = true, .unset = tr("output.projectFolder") });
        m_outputPath = { m_outputName, m_texts.back().control, m_texts.back().control->GetNextSibling() };
        const auto runDir = textRow("output.runDir", { .value = &TargetSettings::runDir, .isFolder = true, .unset = tr("output.programFolder") });
        alignLabels({ name, folder, runDir });
        m_outputNote = text(tr("output.note"));
        m_outputNote->SetName("output.note");
        m_outputNote->Wrap(FromDIP(kNoteWidth));
        m_libraryOnly = {
            listField("output.publicIncludes", { .value = &TargetSettings::publicIncludes, .isFolders = true }),
            listField("output.publicDefines", { .value = &TargetSettings::publicDefines }),
        };
    });
}

void ProjectBuildPage::createCommandsTab() {
    addTab(Tab::Commands, "commands", [&] {
        const auto before = textRow("commands.before", { .value = &TargetSettings::before });
        const auto after = textRow("commands.after", { .value = &TargetSettings::after });
        alignLabels({ before, after });
        for (const auto* key : { "commands.note", "commands.variables" }) {
            text(tr(key))->Wrap(FromDIP(kNoteWidth));
        }
    });
}

template<std::invocable Func>
auto ProjectBuildPage::row(const wxString& key, Func&& addField) -> Unowned<wxStaticText> {
    Unowned<wxStaticText> label;
    hbox({ .alignment = SmartBoxSizer::Alignment::Center, .margin = false }, [&] {
        label = text(tr(key), { .expand = false });
        wxControl* field = std::invoke(std::forward<Func>(addField));
        field->SetName(key);
        connect(label, field);
    });
    return label;
}

auto ProjectBuildPage::textRow(const wxString& key, TextField field) -> Unowned<wxStaticText> {
    const auto label = row(key, [&] {
        const auto control = textField({ .proportion = 1, .expand = false });
        control->Bind(wxEVT_TEXT, [this, index = m_texts.size()](wxCommandEvent&) { readText(m_texts[index]); });
        if (field.isFolder || field.isFile) {
            button("...", { .expand = false })->Bind(wxEVT_BUTTON, [this, control, isFile = field.isFile](wxCommandEvent&) {
                if (const auto path = isFile ? askMakefile() : askFolder(); !path.empty()) {
                    control->SetValue(path);
                }
            });
        }
        field.control = control;
        return control;
    });
    field.label = label;
    m_texts.push_back(std::move(field));
    return label;
}

auto ProjectBuildPage::listField(const wxString& key, ListField field, const int proportion) -> wxSizer* {
    wxSizer* all = nullptr;
    vbox({ .proportion = proportion, .margin = false }, [&] {
        all = currentSizer();
        const auto label = text(tr(key));
        const auto inherited = text("-", {}, wxID_ANY, wxST_ELLIPSIZE_END | wxST_NO_AUTORESIZE);
        inherited->SetMinSize(wxSize(1, -1)); // a long list must not make the dialog wider
        inherited->SetForegroundColour(greyOf(wxSYS_COLOUR_BTNTEXT, wxSYS_COLOUR_BTNFACE));
        inherited->SetName(key + ".inherited");
        hbox({ .proportion = 1, .margin = false }, [&] {
            const auto control = textField({ .proportion = 1 }, wxID_ANY, wxTE_MULTILINE);
            control->SetName(key);
            control->SetMinSize(FromDIP(wxSize(-1, kListHeight)));
#ifdef __WXOSX__
            control->OSXDisableAllSmartSubstitutions(); // the compiler needs straight quotes
#endif
            control->Bind(wxEVT_TEXT, [this, index = m_lists.size()](wxCommandEvent&) { readList(m_lists[index]); });
            connect(label, control);
            if (field.isFolders) {
                button(tr("folders.add"), { .expand = false })->Bind(wxEVT_BUTTON, [this, control](wxCommandEvent&) {
                    if (const auto folder = askFolder(); !folder.empty()) {
                        auto folders = splitLines(control->GetValue());
                        folders.push_back(folder);
                        control->SetValue(joinLines(folders));
                    }
                });
            }
            field.control = control;
        });
        field.label = label;
        field.inherited = inherited;
    });
    m_lists.push_back(field);
    return all;
}

void ProjectBuildPage::alignLabels(const std::vector<wxStaticText*>& labels) {
    for (auto* label : labels) {
        setBold(label, true);
    }
    Panel::alignLabels(labels);
    for (auto* label : labels) {
        setBold(label, false);
    }
}

auto ProjectBuildPage::askFolder() -> wxString {
    const auto& root = m_project.getRoot()->path;
    wxDirDialog dlg(this, tr("folders.choose"), toWxString(root), wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
    return dlg.ShowModal() == wxID_OK ? relativeFolder(root, toFsPath(dlg.GetPath())) : wxString {};
}

auto ProjectBuildPage::askMakefile() -> wxString {
    const auto& root = m_project.getRoot()->path;
    wxFileDialog dlg(this, tr("make.choose"), toWxString(root), wxString {}, wxFileSelectorDefaultWildcardStr, wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    return dlg.ShowModal() == wxID_OK ? relativeFile(root, toFsPath(dlg.GetPath())) : wxString {};
}

void ProjectBuildPage::updateTabs() {
    const bool isMake = m_settings.method == BuildSettings::Method::Makefile;
    std::size_t place = 0;
    for (const auto tab : { Tab::Makefile, Tab::Compiler, Tab::Folders, Tab::Linker, Tab::Output, Tab::Commands }) {
        const auto& page = m_pages.at(std::to_underlying(tab));
        const bool isWanted = tab == Tab::Makefile ? isMake : tab != Tab::Linker || !isMake;
        const auto found = m_tabs->FindPage(page.window);
        if (isWanted && found == wxNOT_FOUND) {
            m_tabs->InsertPage(place, page.window, page.title, tab == Tab::Makefile);
            if (tab == Tab::Makefile) { // choosing make has filled in what most makefiles need
                showList(*std::ranges::find(m_lists, &TargetSettings::makeArguments, &ListField::value));
            }
        } else if (!isWanted && found != wxNOT_FOUND) {
            m_tabs->RemovePage(static_cast<std::size_t>(found));
            page.window->Hide(); // not everywhere done by that
        }
        place += isWanted ? 1 : 0;
    }
    for (auto* field : m_compilerOnly) {
        field->Enable(!isMake);
    }
}

void ProjectBuildPage::updateVisibility() {
    updateTabs();
    const auto* options = m_project.getSourceOptions(m_settings);
    const bool isFixed = options != nullptr && !options->output.empty();
    for (auto* field : m_outputPath) {
        field->Enable(!isFixed);
    }
    if (const auto note = isFixed ? describeSourceOptions(getContext(), m_project) : tr("output.note"); note != m_shownNote) {
        m_shownNote = note;
        m_outputNote->SetLabelText(note);
        m_outputNote->Wrap(FromDIP(kNoteWidth));
    }
    showSubsystems();
    for (auto* sizer : m_libraryOnly) {
        sizer->ShowItems(m_settings.type != BuildSettings::OutputType::Executable);
    }
    for (const auto& field : m_lists) {
        if (field.control->IsShown()) {
            field.inherited->Show(!isDefault() && !(m_settings.defaults.*field.value).empty());
        }
    }
    for (auto* tab : m_tabs->GetChildren()) {
        tab->Layout();
    }
}

// ---------------------------------------------------------------------------
// Values
// ---------------------------------------------------------------------------

auto ProjectBuildPage::selected() const -> TargetSettings& {
    return isDefault() ? m_settings.defaults : m_settings.targets[m_selected - 1].settings;
}

auto ProjectBuildPage::selectedId() const -> BuildTarget::Id {
    return isDefault() ? BuildTarget::Id {} : m_settings.targets[m_selected - 1].id;
}

void ProjectBuildPage::mark(wxStaticText* label, const bool hasOwn) const {
    setBold(label, hasOwn && !isDefault());
}

void ProjectBuildPage::select(const std::size_t index) {
    const wxWindowUpdateLocker locker(this);
    m_selected = index;
    m_targets->SetSelection(static_cast<int>(index));
    m_removeButton->Enable(!isDefault());
    m_upButton->Enable(index > 1);
    m_downButton->Enable(!isDefault() && index < m_settings.targets.size());

    m_name->ChangeValue(isDefault() ? tr("targets.default") : m_settings.targets[index - 1].name);
    m_name->Enable(!isDefault());
    m_note->SetLabel(isDefault() ? tr("targets.defaultNote") : wxString {});

    const auto& own = selected();
    const auto& defaults = m_settings.defaults;
    for (const auto& field : m_texts) {
        field.control->SetHint(isDefault() || (defaults.*field.value).empty() ? field.unset : defaults.*field.value);
        field.control->ChangeValue(own.*field.value);
        mark(field.label, !(own.*field.value).empty());
    }
    for (const auto& field : m_lists) {
        showList(field);
    }
    showConfigurations();
    showFlags();
    updateVisibility(); // also the window type
}

void ProjectBuildPage::readText(const TextField& field) const {
    const auto clean = field.isFolder || field.isFile ? cleanFolder : trimmed;
    auto value = clean(field.control->GetValue());
    if (!isDefault() && value == clean(m_settings.defaults.*field.value)) {
        value.clear();
    }
    mark(field.label, !value.empty());
    selected().*field.value = std::move(value);
}

void ProjectBuildPage::readList(const ListField& field) const {
    auto items = splitLines(field.control->GetValue());
    if (field.isFolders) {
        std::ranges::transform(items, items.begin(), cleanFolder);
    }
    mark(field.label, !items.empty());
    selected().*field.value = std::move(items);
    showInherited(field); // a define may replace one of them
}

void ProjectBuildPage::showList(const ListField& field) const {
    const auto& items = selected().*field.value;
    field.control->ChangeValue(joinLines(items));
    mark(field.label, !items.empty());
    showInherited(field);
}

void ProjectBuildPage::showInherited(const ListField& field) const {
    auto items = m_settings.defaults.*field.value;
    if (field.value == &TargetSettings::defines || field.value == &TargetSettings::publicDefines) {
        items = inheritedDefines(items, selected().*field.value);
    }
    wxString text;
    for (const auto& item : items) {
        text += (text.empty() ? "" : ", ") + item;
    }
    field.inherited->SetLabelText(wxString::Format(tr("targets.fromDefault"), text.empty() ? wxString("-") : text));
    field.inherited->SetToolTip(joinLines(items));
}

void ProjectBuildPage::readOtherFlags() {
    auto& own = selected();
    if (const auto text = m_otherFlags->GetValue(); text != splitFlags(own.flags).others) {
        changeOtherFlags(isDefault() ? wxString {} : m_settings.defaults.flags, own.flags, own.flagsOff, text);
        showFlags();
    }
}

void ProjectBuildPage::showFlags() {
    const auto& own = selected();
    const auto inherited = isDefault() ? wxString {} : m_settings.defaults.flags;
    const auto used = splitFlags(combineFlags(inherited, own.flags, own.flagsOff));
    const auto defaults = splitFlags(m_settings.defaults.flags);
    const auto ownOn = splitFlags(own.flags);
    const auto ownOff = splitFlags(own.flagsOff);
    const auto black = wxSystemSettings::GetColour(wxSYS_COLOUR_LISTBOXTEXT);
    const auto grey = greyOf(wxSYS_COLOUR_LISTBOXTEXT, wxSYS_COLOUR_LISTBOX);
    for (std::size_t index = 0; index < kKnownFlags.size(); index++) {
        auto* box = m_flagBoxes.at(index);
        const bool isOn = used.ticked.at(index);
        // Also when Default has the same since: the target keeps its own when that changes again.
        const bool isChanged = !isDefault() && (isOn != defaults.ticked.at(index) || ownOn.ticked.at(index) || ownOff.ticked.at(index));
        box->SetValue(isOn);
        setBold(box, isChanged);
        if (const auto& colour = isDefault() || isChanged ? black : grey; box->GetForegroundColour() != colour) {
            box->SetForegroundColour(colour);
            box->Refresh();
        }
    }
    m_otherFlags->SetHint(splitFlags(combineFlags(inherited, {}, own.flagsOff)).others);
    const auto others = splitFlags(own.flags).others;
    m_otherFlags->ChangeValue(others);
    mark(m_otherFlagsLabel, !others.empty());
}

void ProjectBuildPage::showConfigurations() {
    if (m_configuration == nullptr) {
        return;
    }
    const auto& catalog = getContext().getCompilerManager().catalog();
    const auto& active = catalog.resolveByPinnedSlug(std::nullopt);
    const auto own = m_options.getConfiguration(selectedId());
    const auto ofDefault = isDefault() ? wxString {} : m_options.getConfiguration({});
    const auto textOf = [&](const wxString& slug) {
        if (slug.empty()) {
            return wxString::Format(tr("compiler.configurationActive"), active.displayName);
        }
        // One that isn't there any more is replaced by the active one, as in a build.
        const auto* found = catalog.find(slug);
        return found != nullptr ? found->displayName : wxString::Format(tr("compiler.configurationMissing"), active.displayName);
    };

    // The first entry is what is used without an own value, with the same text as on the page of Default.
    m_configurations = { wxString {} };
    m_configuration->Clear();
    m_configuration->Append(textOf(ofDefault));
    const auto add = [&](const wxString& slug) {
        m_configurations.push_back(slug);
        m_configuration->Append(textOf(slug));
    };
    const bool isOther = !own.empty() && own != ofDefault;
    if (isOther && catalog.find(own) == nullptr) {
        add(own);
    }
    const auto* found = catalog.find(ofDefault);
    const auto& first = found != nullptr ? *found : active;
    for (const auto* config : catalog.menuConfigs(own)) {
        if (config->slug != first.slug || (isOther && config->slug == own)) { // the first entry has that
            add(config->slug);
        }
    }
    m_configuration->SetSelection(indexOrFirst(m_configurations, own));
    mark(m_configurationLabel, !own.empty());
}

void ProjectBuildPage::showSubsystems() {
    using Subsystem = TargetSettings::Subsystem;
    const auto nameOf = [&](const Subsystem subsystem) { return tr(subsystem == Subsystem::Gui ? "linker.gui" : "linker.console"); };
    const auto& own = selected().subsystem;
    const auto* options = m_project.getSourceOptions(m_settings);
    const bool isFixed = options != nullptr && options->subsystem;
    m_subsystem->Enable(!isFixed);
    if (isFixed) {
        m_subsystem->Clear();
        m_subsystem->Append(nameOf(*options->subsystem));
        m_subsystem->SetSelection(0);
        mark(m_subsystemLabel, false);
        return;
    }
    const auto ofDefault = isDefault() ? std::nullopt : m_settings.defaults.subsystem;

    // The first entry is what is used without an own value.
    m_subsystems = { std::nullopt };
    m_subsystem->Clear();
    m_subsystem->Append(ofDefault ? nameOf(*ofDefault) : tr("linker.asConfiguration"));
    for (const auto subsystem : { Subsystem::Console, Subsystem::Gui }) {
        if (subsystem != ofDefault) { // the first entry has that
            m_subsystems.emplace_back(subsystem);
            m_subsystem->Append(nameOf(subsystem));
        }
    }
    m_subsystem->SetSelection(indexOrFirst(m_subsystems, own));
    mark(m_subsystemLabel, own.has_value());
}

// ---------------------------------------------------------------------------
// Targets
// ---------------------------------------------------------------------------

void ProjectBuildPage::insertTarget(BuildTarget target) {
    m_targets->Append(target.name);
    m_settings.targets.push_back(std::move(target));
    select(m_settings.targets.size());
}

void ProjectBuildPage::addTarget() {
    wxTextEntryDialog dlg(this, tr("targets.namePrompt"), tr("targets.add"));
    while (dlg.ShowModal() == wxID_OK) {
        const auto name = trimmed(dlg.GetValue());
        if (const auto problem = findNameProblem(name, {}); !problem.empty()) {
            wxMessageBox(problem, tr("targets.add"), wxICON_WARNING | wxOK, this);
            continue;
        }
        insertTarget({ .id = m_settings.makeTargetId(), .name = name });
        return;
    }
}

void ProjectBuildPage::copyTarget() {
    // A copy of Default has nothing of its own, and so is the same as that.
    BuildTarget copy { .id = m_settings.makeTargetId(), .name = m_targets->GetStringSelection() };
    if (!isDefault()) {
        copy = m_settings.targets[m_selected - 1];
        copy.id = m_settings.makeTargetId();
        m_options.setConfiguration(copy.id, m_options.getConfiguration(selectedId()));
    }
    do {
        copy.name = trimmed(copy.name + " " + tr("targets.copySuffix"));
    } while (isNameTaken(copy.name, {}));
    insertTarget(std::move(copy));
}

void ProjectBuildPage::removeTarget() {
    const auto target = m_settings.targets.begin() + static_cast<std::ptrdiff_t>(m_selected) - 1;
    const auto question = wxString::Format(tr("targets.removeConfirm"), target->name);
    if (wxMessageBox(question, tr("targets.remove"), wxICON_QUESTION | wxYES_NO, this) != wxYES) {
        return;
    }
    m_options.setConfiguration(target->id, {});
    if (m_options.target == target->id) {
        m_options.target = {};
    }
    m_settings.targets.erase(target);
    m_targets->Delete(static_cast<unsigned>(m_selected));
    select(0);
}

void ProjectBuildPage::moveTarget(const int by) {
    const auto other = static_cast<std::size_t>(static_cast<int>(m_selected) + by);
    std::swap(m_settings.targets[m_selected - 1], m_settings.targets[other - 1]);
    for (const auto index : { m_selected, other }) {
        m_targets->SetString(static_cast<unsigned>(index), m_settings.targets[index - 1].name);
    }
    select(other);
}

void ProjectBuildPage::renameTarget() {
    auto& target = m_settings.targets[m_selected - 1];
    target.name = trimmed(m_name->GetValue());
    m_targets->SetString(static_cast<unsigned>(m_selected), target.name);
}

auto ProjectBuildPage::isNameTaken(const wxString& name, const BuildTarget::Id id) const -> bool {
    return name.IsSameAs(kDefaultTargetName, false) || std::ranges::any_of(m_settings.targets, [&](const BuildTarget& other) {
        return other.id != id && other.name.IsSameAs(name, false);
    });
}

auto ProjectBuildPage::findNameProblem(const wxString& name, const BuildTarget::Id id) const -> wxString {
    if (name.empty()) {
        return tr("targets.nameRequired");
    }
    if (!isValidFileName(name)) {
        return wxString::Format(tr("targets.nameInvalid"), name);
    }
    return isNameTaken(name, id) ? wxString::Format(tr("targets.nameTaken"), name) : wxString {};
}

auto ProjectBuildPage::validate() -> bool {
    readOtherFlags();
    const auto reject = [&](const std::size_t index, const std::optional<Tab> tab, wxTextCtrl* field, const wxString& message) {
        selectTab();
        if (tab) {
            m_tabs->SetSelection(static_cast<std::size_t>(m_tabs->FindPage(m_pages.at(std::to_underlying(*tab)).window)));
        }
        select(index);
        field->SetFocus();
        wxMessageBox(message, tr("title"), wxICON_WARNING | wxOK, this);
        return false;
    };
    for (std::size_t index = 0; index <= m_settings.targets.size(); index++) {
        if (index > 0) {
            const auto& target = m_settings.targets[index - 1];
            if (const auto problem = findNameProblem(target.name, target.id); !problem.empty()) {
                return reject(index, std::nullopt, m_name, problem);
            }
        }
        const auto& settings = index > 0 ? m_settings.targets[index - 1].settings : m_settings.defaults;
        const bool usesFlags = m_settings.method != BuildSettings::Method::Makefile;
        const auto problem = usesFlags ? describeRefusedFlag(settings.flags, getContext().getConfigManager().locale()) : wxString {};
        if (!problem.empty()) {
            return reject(index, Tab::Compiler, m_otherFlags, problem);
        }
        if (!isValidOutputName(settings.name)) {
            return reject(index, Tab::Output, m_outputName, wxString::Format(tr("output.invalidName"), settings.name));
        }
    }
    return true;
}

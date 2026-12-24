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
constexpr int kFlagListHeight = 190;
constexpr int kListHeight = 50; ///< Of a field for a list, three lines.

/// What is replaced in every field, see `resolveSettings`.
constexpr auto kTags = "<$target>  <$system>  <$name>";

/// The tooltip of a field. `tip` is what else can be in it.
auto makeTip(const wxString& tip) -> wxString {
    return tip.empty() ? wxString(kTags) : tip + "\n" + kTags;
}

auto trimmed(const wxString& text) -> wxString {
    return text.Strip(wxString::both);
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
    select(static_cast<std::size_t>(&m_settings.getTarget(m_options.target) - m_settings.targets.data()));
}

void ProjectBuildPage::createTargetList() {
    vbox({ .margin = false }, [&] {
        wxArrayString names;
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
        const auto run = textRow("make.run", { .value = &TargetSettings::makeRun, .unset = tr("make.noRunRule"), .tip = "make run ARGS=..." });
        const auto clean = textRow("make.clean", { .value = &TargetSettings::makeClean, .unset = kDefaultCleanRule });
        alignLabels({ file, build, run, clean });
        listField("make.arguments", { .value = &TargetSettings::makeArguments, .tip = "DEBUG=1\n-j4\nFBC=<$fbc>" });
    });
}

void ProjectBuildPage::createCompilerTab() {
    addTab(Tab::Compiler, "compiler", [&] {
        if (getContext().getWorkspaceManager().hasOwnOptions(m_project)) { // the others are built with that of their user
            const auto label = row("compiler.configuration", [&] {
                m_configuration = choice(wxArrayString {}, { .proportion = 1, .expand = false });
                m_configuration->SetMinSize(FromDIP(wxSize(kConfigurationWidth, -1)));
                m_configuration->SetToolTip(tr("compiler.configurationNote"));
                m_configuration->Bind(wxEVT_CHOICE, [this](const wxCommandEvent& event) {
                    m_options.setConfiguration(target().id, m_configurations[static_cast<std::size_t>(event.GetSelection())]);
                });
                return m_configuration;
            });
            alignLabels({ label });
        }
        createFlagList();
        const auto others = row("compiler.others", [&] {
            m_otherFlags = textField({ .proportion = 1, .expand = false });
            m_otherFlags->Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent& event) {
                event.Skip();
                readOtherFlags();
            });
            return m_otherFlags;
        });
        alignLabels({ others });
        listField("compiler.defines", { .value = &TargetSettings::defines, .tip = "LOG_LEVEL=2\nTITLE=\"My app\"" }, 0); // a larger dialog shows more flags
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
            changeFlag(target().settings.flags, index, event.IsChecked());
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
    });
}

void ProjectBuildPage::createLinkerTab() {
    addTab(Tab::Linker, "linker", [&] {
        listField("linker.libraries", { .value = &TargetSettings::libraries, .tip = "#inclib \"...\"" });
        const auto linker = textRow("linker.linkerFlags", { .value = &TargetSettings::linkerFlags });
        const auto assembler = textRow("linker.assemblerFlags", { .value = &TargetSettings::assemblerFlags });
        const auto compiler = textRow("linker.cFlags", { .value = &TargetSettings::cFlags });
        const auto subsystem = row("linker.subsystem", [&] {
            wxArrayString types; // the first one, then by the value of `Subsystem`
            types.Add(tr("linker.asConfiguration"));
            types.Add(tr("linker.console"));
            types.Add(tr("linker.gui"));
            m_subsystem = choice(types, { .proportion = 1, .expand = false });
            m_subsystem->Bind(wxEVT_CHOICE, [this](const wxCommandEvent& event) {
                using Subsystem = TargetSettings::Subsystem; // the first entry is for none
                const auto selection = event.GetSelection();
                target().settings.subsystem = selection > 0 ? std::optional { static_cast<Subsystem>(selection - 1) } : std::nullopt;
            });
            return m_subsystem;
        });
        alignLabels({ linker, assembler, compiler, subsystem });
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
        m_sourceOptions = text("", {}, wxID_ANY, wxST_ELLIPSIZE_END | wxST_NO_AUTORESIZE);
        m_sourceOptions->SetMinSize(wxSize(1, -1)); // as on the page General
        m_sourceOptions->SetName("output.sourceOptions");
        m_libraryOnly = {
            listField("output.publicIncludes", { .value = &TargetSettings::publicIncludes, .isFolders = true }),
            listField("output.publicDefines", { .value = &TargetSettings::publicDefines }),
        };
    });
}

void ProjectBuildPage::createCommandsTab() {
    addTab(Tab::Commands, "commands", [&] {
        const wxString variables = "FBIDE_PROJECT_DIR\nFBIDE_OUTPUT\nFBIDE_TARGET\nFBIDE_SYSTEM\nFBIDE_FBC";
        const auto before = textRow("commands.before", { .value = &TargetSettings::before, .tip = variables });
        const auto after = textRow("commands.after", { .value = &TargetSettings::after, .tip = variables });
        alignLabels({ before, after });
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
        control->SetHint(field.unset);
        control->SetToolTip(makeTip(field.tip));
        field.control = control;
        return control;
    });
    m_texts.push_back(std::move(field));
    return label;
}

auto ProjectBuildPage::listField(const wxString& key, ListField field, const int proportion) -> wxSizer* {
    wxSizer* all = nullptr;
    vbox({ .proportion = proportion, .margin = false }, [&] {
        all = currentSizer();
        const auto label = text(tr(key));
        hbox({ .proportion = 1, .margin = false }, [&] {
            const auto control = textField({ .proportion = 1 }, wxID_ANY, wxTE_MULTILINE);
            control->SetName(key);
            control->SetMinSize(FromDIP(wxSize(-1, kListHeight)));
            control->SetToolTip(makeTip(field.tip));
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
    });
    m_lists.push_back(field);
    return all;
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
    const auto shown = isFixed ? describeSourceOptions(getContext(), m_project) : wxString {};
    m_sourceOptions->SetLabelText(shown);
    m_sourceOptions->SetToolTip(shown);
    m_sourceOptions->Show(isFixed);
    showSubsystems();
    for (auto* sizer : m_libraryOnly) {
        sizer->ShowItems(m_settings.type != BuildSettings::OutputType::Executable);
    }
    for (auto* tab : m_tabs->GetChildren()) {
        tab->Layout();
    }
}

// ---------------------------------------------------------------------------
// Values
// ---------------------------------------------------------------------------

auto ProjectBuildPage::target() const -> BuildTarget& {
    return m_settings.targets[m_selected];
}

void ProjectBuildPage::select(const std::size_t index) {
    const wxWindowUpdateLocker locker(this);
    m_selected = index;
    m_targets->SetSelection(static_cast<int>(index));
    m_removeButton->Enable(m_settings.targets.size() > 1);
    m_upButton->Enable(index > 0);
    m_downButton->Enable(index + 1 < m_settings.targets.size());

    m_name->ChangeValue(target().name);
    for (const auto& field : m_texts) {
        field.control->ChangeValue(target().settings.*field.value);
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
    target().settings.*field.value = clean(field.control->GetValue());
}

void ProjectBuildPage::readList(const ListField& field) const {
    auto items = splitLines(field.control->GetValue());
    if (field.isFolders) {
        std::ranges::transform(items, items.begin(), cleanFolder);
    }
    target().settings.*field.value = std::move(items);
}

void ProjectBuildPage::showList(const ListField& field) const {
    field.control->ChangeValue(joinLines(target().settings.*field.value));
}

void ProjectBuildPage::readOtherFlags() {
    auto& flags = target().settings.flags;
    if (const auto text = m_otherFlags->GetValue(); text != splitFlags(flags).others) {
        changeOtherFlags(flags, text);
        showFlags();
    }
}

void ProjectBuildPage::showFlags() {
    const auto view = splitFlags(target().settings.flags);
    for (std::size_t index = 0; index < kKnownFlags.size(); index++) {
        m_flagBoxes.at(index)->SetValue(view.ticked.at(index));
    }
    m_otherFlags->ChangeValue(view.others);
}

void ProjectBuildPage::showConfigurations() {
    if (m_configuration == nullptr) {
        return;
    }
    const auto& catalog = getContext().getCompilerManager().catalog();
    const auto& active = catalog.resolveByPinnedSlug(std::nullopt);
    const auto chosen = m_options.getConfiguration(target().id);

    // The first entry is what is used without a choice.
    m_configurations = { wxString {} };
    m_configuration->Clear();
    m_configuration->Append(wxString::Format(tr("compiler.configurationActive"), active.displayName));
    const auto add = [&](const wxString& slug, const wxString& name) {
        m_configurations.push_back(slug);
        m_configuration->Append(name);
        if (slug == chosen) {
            m_configuration->SetSelection(static_cast<int>(m_configurations.size()) - 1);
        }
    };
    m_configuration->SetSelection(0);
    if (!chosen.empty() && catalog.find(chosen) == nullptr) { // replaced by the active one, as in a build
        add(chosen, wxString::Format(tr("compiler.configurationMissing"), active.displayName));
    }
    for (const auto* config : catalog.menuConfigs(chosen)) {
        if (config->slug != active.slug || config->slug == chosen) { // the first entry has that
            add(config->slug, config->displayName);
        }
    }
}

void ProjectBuildPage::showSubsystems() {
    const auto* options = m_project.getSourceOptions(m_settings);
    const bool isFixed = options != nullptr && options->subsystem;
    const auto& shown = isFixed ? options->subsystem : target().settings.subsystem;
    m_subsystem->SetSelection(shown ? std::to_underlying(*shown) + 1 : 0);
    m_subsystem->Enable(!isFixed);
}

// ---------------------------------------------------------------------------
// Targets
// ---------------------------------------------------------------------------

void ProjectBuildPage::insertTarget(BuildTarget target) {
    m_targets->Append(target.name);
    m_settings.targets.push_back(std::move(target));
    select(m_settings.targets.size() - 1);
}

auto ProjectBuildPage::askName(const wxString& title, const wxString& name) -> wxString {
    wxTextEntryDialog dlg(this, tr("targets.namePrompt"), title, name);
    dlg.Bind(wxEVT_INIT_DIALOG, [&dlg](wxInitDialogEvent&) {
        dlg.TransferDataToWindow(); // fills in the name
        if (auto* field = wxDynamicCast(dlg.FindWindow(wxTextCtrlNameStr), wxTextCtrl)) {
            field->SelectAll(); // so typing replaces it
        }
    });
    while (dlg.ShowModal() == wxID_OK) {
        auto chosen = trimmed(dlg.GetValue());
        const auto problem = findNameProblem(chosen, {});
        if (problem.empty()) {
            return chosen;
        }
        wxMessageBox(problem, title, wxICON_WARNING | wxOK, this);
    }
    return {};
}

void ProjectBuildPage::addTarget() {
    BuildTarget added { .id = m_settings.makeTargetId(), .name = askName(tr("targets.add"), {}) };
    if (added.name.empty()) {
        return;
    }
    if (m_settings.method == BuildSettings::Method::Makefile) {
        added.settings.makeArguments.emplace_back(kCompilerForMake); // as when make is chosen
    }
    insertTarget(std::move(added));
}

void ProjectBuildPage::copyTarget() {
    auto copy = target();
    copy.id = m_settings.makeTargetId();
    do {
        copy.name = trimmed(copy.name + " " + tr("targets.copySuffix"));
    } while (isNameTaken(copy.name, {}));
    copy.name = askName(tr("targets.copy"), copy.name);
    if (copy.name.empty()) {
        return;
    }
    m_options.setConfiguration(copy.id, m_options.getConfiguration(target().id));
    insertTarget(std::move(copy));
}

void ProjectBuildPage::removeTarget() {
    const auto question = wxString::Format(tr("targets.removeConfirm"), target().name);
    if (wxMessageBox(question, tr("targets.remove"), wxICON_QUESTION | wxYES_NO, this) != wxYES) {
        return;
    }
    const auto id = target().id;
    m_options.setConfiguration(id, {});
    if (m_options.target == id) {
        m_options.target = {};
    }
    m_settings.targets.erase(m_settings.targets.begin() + static_cast<std::ptrdiff_t>(m_selected));
    m_targets->Delete(static_cast<unsigned>(m_selected));
    select(std::min(m_selected, m_settings.targets.size() - 1));
}

void ProjectBuildPage::moveTarget(const int by) {
    const auto other = static_cast<std::size_t>(static_cast<int>(m_selected) + by);
    std::swap(m_settings.targets[m_selected], m_settings.targets[other]);
    for (const auto index : { m_selected, other }) {
        m_targets->SetString(static_cast<unsigned>(index), m_settings.targets[index].name);
    }
    select(other);
}

void ProjectBuildPage::renameTarget() {
    target().name = trimmed(m_name->GetValue());
    m_targets->SetString(static_cast<unsigned>(m_selected), target().name);
}

auto ProjectBuildPage::isNameTaken(const wxString& name, const BuildTarget::Id id) const -> bool {
    return std::ranges::any_of(m_settings.targets, [&](const BuildTarget& other) {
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
    for (std::size_t index = 0; index < m_settings.targets.size(); index++) {
        const auto& [id, name, settings] = m_settings.targets[index];
        if (const auto problem = findNameProblem(name, id); !problem.empty()) {
            return reject(index, std::nullopt, m_name, problem);
        }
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

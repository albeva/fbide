//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "ui/controls/Panel.hpp"
#include "workspace/BuildFlags.hpp"
#include "workspace/BuildSettings.hpp"
#include "workspace/ProjectOptions.hpp"

namespace fbide {
class Project;
struct ResolvedCompilerConfig;

/// The targets of the project and their settings. The list on the left has *Default*
/// and the targets. The tabs show what a build of the selected one uses: grey is what
/// comes from *Default*, bold is what the target has for itself.
class ProjectBuildPage final : public Panel {
public:
    NO_COPY_AND_MOVE(ProjectBuildPage)

    /// Construct without populating widgets; `create()` builds the UI. Changes the
    /// targets of `settings` and their compiler configurations in `options`, which belong
    /// to the dialog.
    ProjectBuildPage(Context& ctx, wxWindow* parent, const Project& project, BuildSettings& settings, ProjectOptions& options);
    /// Build the page widgets.
    void create() override;
    /// Reject names and flags that can't be used in any of the targets; goes to
    /// the first one and says why.
    auto validate() -> bool override;
    /// Nothing to do, as all changes are in what the dialog edits.
    void apply() override {}

    /// Show the tabs and fields that make sense for the output type and the method, which are chosen on
    /// another page, and for what the source decides.
    void updateVisibility();

private:
    /// The tabs in their order. The first one is only there for make, the linker only without.
    enum class Tab : std::uint8_t {
        Makefile,
        Compiler,
        Folders,
        Linker,
        Output,
        Commands,
    };

    /// A field for a text. When it is empty it has as a hint what is used instead: the
    /// value of *Default*, or `unset` when that is empty too.
    struct TextField final {
        wxString TargetSettings::* value;
        bool isFolder = false;
        bool isFile = false;
        wxString unset {};
        wxStaticText* label = nullptr;
        wxTextCtrl* control = nullptr;
    };
    /// A field for a list, with an item in each line. The entries of *Default* are in a
    /// line above it.
    struct ListField final {
        std::vector<wxString> TargetSettings::* value;
        bool isFolders = false;
        wxStaticText* label = nullptr;
        wxStaticText* inherited = nullptr;
        wxTextCtrl* control = nullptr;
    };

    void createTargetList();
    void createNameRow();
    /// Add the page for `tab`. All are there at first, so there is room for each.
    void addTab(Tab tab, const wxString& key, const std::function<void()>& createFields);
    void createMakefileTab();
    void createCompilerTab();
    void createFoldersTab();
    void createLinkerTab();
    void createOutputTab();
    void createCommandsTab();
    /// The list of checkboxes for `kKnownFlags`.
    void createFlagList();

    /// A label with `addField()` next to it. Returns the label.
    template<std::invocable Func>
    auto row(const wxString& key, Func&& addField) -> Unowned<wxStaticText>;
    /// The same for a text, with a button that picks a folder when it is for one.
    auto textRow(const wxString& key, TextField field) -> Unowned<wxStaticText>;
    /// A label with a field for a list below it, and a button that adds folders.
    /// `proportion` is its share of the height that a larger dialog adds. Returns the sizer
    /// with all of it, to show or hide.
    auto listField(const wxString& key, ListField field, int proportion = 1) -> wxSizer*;
    /// Like `Panel::alignLabels`, with room for bold text, so that no field moves when a label becomes that.
    static void alignLabels(const std::vector<wxStaticText*>& labels);
    /// Let the user pick a folder. Returns it as the `.fbp` has it; empty when cancelled.
    [[nodiscard]] auto askFolder() -> wxString;
    /// The same for the makefile.
    [[nodiscard]] auto askMakefile() -> wxString;
    void updateTabs();

    [[nodiscard]] auto isDefault() const -> bool { return m_selected == 0; }
    /// The settings and id of the selected target, or of *Default*.
    [[nodiscard]] auto selected() const -> TargetSettings&;
    [[nodiscard]] auto selectedId() const -> BuildTarget::Id;

    /// Make `label` bold when the target has its own value for what stands next to it.
    void mark(wxStaticText* label, bool hasOwn) const;

    /// Select the target at `index` of the list and show its values.
    void select(std::size_t index);
    /// The user changed a field. Keeps nothing that is the same as in *Default*.
    void readText(const TextField& field) const;
    void readList(const ListField& field) const;
    /// Take over what was typed as other options.
    void readOtherFlags();
    void showFlags();
    void showList(const ListField& field) const;
    void showInherited(const ListField& field) const;
    void showConfigurations();
    void showSubsystems();

    void addTarget();
    void copyTarget();
    void removeTarget();
    /// Move the target one place up (-1) or down (1).
    void moveTarget(int by);
    void renameTarget();
    /// Add `target` to the end of the list and select it.
    void insertTarget(BuildTarget target);
    /// Whether *Default* or a target other than the one with this `id` has the `name`.
    [[nodiscard]] auto isNameTaken(const wxString& name, BuildTarget::Id id) const -> bool;
    /// Why the target with this `id` can't have the `name`; empty when it can.
    [[nodiscard]] auto findNameProblem(const wxString& name, BuildTarget::Id id) const -> wxString;

    [[nodiscard]] auto tr(const wxString& key) const -> wxString;

    const Project& m_project;
    BuildSettings& m_settings;  ///< What the dialog edits.
    ProjectOptions& m_options;  ///< The same.
    std::size_t m_selected = 0; ///< Entry of the list: 0 is *Default*, then come the targets.

    Unowned<wxListBox> m_targets;
    Unowned<wxBitmapButton> m_removeButton;
    Unowned<wxBitmapButton> m_upButton;
    Unowned<wxBitmapButton> m_downButton;
    Unowned<wxTextCtrl> m_name;
    Unowned<wxStaticText> m_note; ///< Only has a text for *Default*.
    Unowned<wxNotebook> m_tabs;
    struct TabPage final {
        wxWindow* window = nullptr;
        wxString title {};
    };
    std::array<TabPage, 6> m_pages; ///< By the value of `Tab`.

    Unowned<wxStaticText> m_configurationLabel;
    Unowned<wxChoice> m_configuration;      ///< Null for a project that the open one uses.
    std::vector<wxString> m_configurations; ///< The slugs of its entries; empty for the first one.
    std::array<wxCheckBox*, kKnownFlags.size()> m_flagBoxes {};
    Unowned<wxStaticText> m_otherFlagsLabel;
    Unowned<wxTextCtrl> m_otherFlags;
    Unowned<wxStaticText> m_subsystemLabel;
    Unowned<wxChoice> m_subsystem;
    std::vector<std::optional<TargetSettings::Subsystem>> m_subsystems; ///< The values of its entries.
    Unowned<wxTextCtrl> m_outputName;
    std::vector<wxWindow*> m_outputPath; ///< The fields that say where the output goes.
    Unowned<wxStaticText> m_outputNote;
    wxString m_shownNote {};               ///< Its text, before it was wrapped.
    std::vector<wxWindow*> m_compilerOnly; ///< Without use for make.
    std::vector<TextField> m_texts;
    std::vector<ListField> m_lists;
    std::vector<wxSizer*> m_libraryOnly; ///< Hidden unless the project is a library.
};

} // namespace fbide

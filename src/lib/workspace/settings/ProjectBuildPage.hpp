//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "SettingsText.hpp"
#include "ui/controls/Panel.hpp"
#include "workspace/BuildSettings.hpp"

namespace fbide {
class Project;

/// The settings that can differ between platforms and profiles. The list on the
/// left picks the layer, and the tabs show the values of that one.
class ProjectBuildPage final : public Panel {
public:
    NO_COPY_AND_MOVE(ProjectBuildPage)

    /// Construct without populating widgets; `create()` builds the UI. Edits the
    /// layers of `settings`, which belong to the dialog.
    ProjectBuildPage(Context& ctx, wxWindow* parent, const Project& project, BuildSettings& settings);
    /// Build the page widgets.
    void create() override;
    /// Reject flags and names that can't be used in any of the layers; goes to
    /// the first one and says why.
    auto validate() -> bool override;
    /// Write what the fields show to the settings of the dialog.
    void apply() override { storeLayer(); }

    /// Show the fields that make sense for the layer and the output type, which
    /// is chosen on another page.
    void updateVisibility();

private:
    /// Order of the tabs.
    enum class Tab : std::uint8_t {
        Compiler,
        Folders,
        Linker,
        Output,
    };

    /// A field for a text. When it is empty in a platform or profile, it shows as a
    /// hint what is used instead: the value of All, or `unset` when that is empty too.
    struct TextField final {
        wxTextCtrl* control;
        wxString BuildLayer::* value;
        bool isFolder = false;
        std::optional<wxString> unset {}; ///< Null when the text is added to that of All.
    };
    /// A field for a list, with an item in each line.
    struct ListField final {
        wxTextCtrl* control;
        std::vector<wxString> BuildLayer::* value;
        bool isFolders = false;
    };

    void createLayerList();
    void createCompilerTab();
    void createFoldersTab();
    void createLinkerTab();
    void createOutputTab();
    /// The list of checkboxes for `kKnownFlags`.
    void createFlagList();

    /// A label with a field next to it, and a button that picks a folder when it is
    /// for one. `key` is the one of the label. Returns the label.
    auto textRow(const wxString& key, TextField field) -> Unowned<wxStaticText>;
    /// A label with a field for a list below it, and a button that adds folders.
    /// Returns all of it, to show or hide.
    auto listField(const wxString& key, ListField field) -> std::vector<wxWindow*>;
    /// Let the user pick a folder. Returns it as the `.fbp` has it; empty when cancelled.
    [[nodiscard]] auto askFolder() -> wxString;

    /// The layer at `index` of the list on the left.
    [[nodiscard]] auto layerAt(std::size_t index) const -> BuildLayer&;
    /// Show the values of the selected layer, or write them back. What the user
    /// didn't touch stays as it was written.
    void loadLayer();
    void storeLayer();
    void showFlags();
    /// Take over what was typed as other options.
    void readOtherFlags();
    /// Select a layer and a tab.
    void goTo(std::size_t layer, Tab tab);

    [[nodiscard]] auto tr(const wxString& key) const -> wxString;

    const Project& m_project;
    BuildSettings& m_settings; ///< What the dialog edits.
    std::size_t m_layer = 0;   ///< The selected one.
    FlagView m_flags;          ///< Those of the selected layer.

    Unowned<wxListBox> m_layers;
    Unowned<wxStaticText> m_note; ///< What the selected layer is for.
    Unowned<wxNotebook> m_tabs;
    std::array<wxCheckBox*, kKnownFlags.size()> m_flagBoxes {};
    Unowned<wxTextCtrl> m_otherFlags;
    Unowned<wxStaticText> m_subsystemLabel;
    Unowned<wxChoice> m_subsystem;
    Unowned<wxTextCtrl> m_outputName;
    std::vector<TextField> m_texts;
    std::vector<ListField> m_lists;
    std::vector<wxWindow*> m_libraryOnly; ///< Hidden unless the project is a library.
};

} // namespace fbide

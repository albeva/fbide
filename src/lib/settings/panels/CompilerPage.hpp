//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "app/Context.hpp"
#include "compiler/CompilerConfigCatalog.hpp"
#include "config/Value.hpp"
#include "ui/controls/InheritableField.hpp"
#include "ui/controls/Panel.hpp"

namespace fbide {
class CompilerConfigCatalog;

/// Compiler settings tab — multi-configuration editor: list on the
/// left, per-config field editor on the right. Edits flow through
/// `CompilerConfigCatalog`. `[compiler]` is snapshotted on `create()`
/// and restored on `cancel()` so the user can roll back any
/// Add / Copy / Remove / Rename / Active / Override.
class CompilerPage final : public Panel {
public:
    NO_COPY_AND_MOVE(CompilerPage)

    explicit CompilerPage(Context& ctx, wxWindow* parent);
    void create() override;
    auto validate() -> bool override;
    void apply() override;
    void cancel() override;

    /// Deep-link focus. `path` is "<config-slug>/<field>" — both
    /// optional. A non-empty, existing slug is selected first; the
    /// field key (see `compilerFieldKey`) chooses which input to focus,
    /// defaulting to the compiler-path field.
    void focusPath(const wxString& path) override;

    /// Run fbc auto-detection (Windows only) and, when it returns a config,
    /// install it over `[compiler]`, reload the catalog, and refresh the UI.
    /// Triggered by the Settings dialog's "Auto detect" button; a no-op on
    /// platforms without the feature.
    void autoDetect();

private:
    /// Locale lookup — resolves keys against the cached
    /// `[dialogs/settings/compiler]` subtree so the full path doesn't
    /// have to be re-resolved on every call.
    [[nodiscard]] auto tr(const wxString& key) const -> wxString {
        return m_locale.get_or(key, key);
    }
    [[nodiscard]] auto catalog() const -> CompilerConfigCatalog&;

    void buildConfigurationsGroup();
    void buildLeftPane();
    void buildRightPane();

    void refreshList();
    void loadSelectedConfig();
    void commitFieldOverrides();
    /// Format the list label for a single configuration — the active
    /// entry gets a localised " (active)" suffix.
    [[nodiscard]] auto formatListLabel(const wxString& slug, const wxString& name) const -> wxString;
    /// Select a slug in the list without rebuilding it.
    void selectSlug(const wxString& slug);
    /// Pairs of {widget, enum value} for every overridable field, in
    /// declaration order. Single source of truth for load / commit /
    /// inherit-toggle loops so the four fields don't have to be re-listed
    /// at every call site.
    [[nodiscard]] auto fieldEntries() const
        -> std::array<std::pair<InheritableField*, CompilerField>, kAllCompilerFields.size()>;

    // Event handlers — matched against the event table in the .cpp.
    void onAddClicked(wxCommandEvent& event);
    void onCopyClicked(wxCommandEvent& event);
    void onRemoveClicked(wxCommandEvent& event);
    void onMoveUpClicked(wxCommandEvent& event);
    void onMoveDownClicked(wxCommandEvent& event);
    void onNameChanged(wxCommandEvent& event);
    void onActiveToggled(wxCommandEvent& event);
    void onShowInMenuToggled(wxCommandEvent& event);
    /// Triggered by any of the four `InheritableField`s when the user
    /// toggles its inherit checkbox. Saves the current override value
    /// on tick-on (so an accidental tick can be undone) and restores
    /// from the memory map on tick-off.
    void onInheritToggled(wxCommandEvent& event);
    /// User picked a different row in the configuration list — commits
    /// the current right-pane state and loads the new selection.
    /// Programmatic re-selections (after Add / Copy / etc.) no-op when
    /// the slug already matches `m_selectedSlug`.
    void onListSelChanged(wxCommandEvent& event);

    /// Locale subtree for `[dialogs/settings/compiler]` — see `tr()`.
    const Value& m_locale;

    /// Snapshot of `[compiler]` captured in `create()`; replayed in
    /// `cancel()` to undo every CRUD mutation the user performed
    /// during the dialog session.
    Value m_compilerSnapshot;

    /// Slug currently shown in the right pane; empty if nothing selected.
    wxString m_selectedSlug;

    /// How many compilers may run at once, see `CompilerManager::kProcessesKey`.
    int m_processes = 0;

    /// The make for projects with a makefile, see `kMakeProgramKey`.
    wxString m_make;
    Unowned<wxTextCtrl> m_makeField;

    Unowned<wxListBox> m_configList;
    Unowned<wxBitmapButton> m_addButton;
    Unowned<wxBitmapButton> m_copyButton;
    Unowned<wxBitmapButton> m_removeButton;
    Unowned<wxBitmapButton> m_moveUpButton;
    Unowned<wxBitmapButton> m_moveDownButton;

    Unowned<wxStaticText> m_nameLabel;
    Unowned<wxTextCtrl> m_nameField;
    Unowned<wxCheckBox> m_activeCheckbox;
    Unowned<wxCheckBox> m_showInMenuCheckbox;

    Unowned<InheritableField> m_pathField;
    Unowned<InheritableField> m_compileField;
    Unowned<InheritableField> m_runField;
    Unowned<InheritableField> m_terminalField;

    /// Per-field memory of the user's last custom override value.
    /// Populated when the user ticks "inherit" so the value can be
    /// restored on a subsequent untick. Cleared whenever a different
    /// configuration is loaded (see `loadSelectedConfig`); naturally
    /// destroyed when the dialog closes.
    std::unordered_map<CompilerField, wxString> m_lastOverrideValues;

    wxDECLARE_EVENT_TABLE();
};

} // namespace fbide

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"

namespace fbide {
class Context;

/**
 * What the context menus of the file browser and the project tree have in
 * common: the menu entries that act on a file or folder, and the checks and
 * prompts around renaming one. All paths are absolute.
 *
 * The owner builds its menu from the `append…` blocks and its own entries, and
 * passes the chosen id to `run` first.
 *
 * **Owned by:** `FileBrowser` and `ProjectTreeView`, one each.
 */
class FileActions final {
public:
    NO_COPY_AND_MOVE(FileActions)

    /// Ids of the shared menu entries. Clear of the command, external-link and
    /// other popup-menu id ranges; an owner's own ids start at `OwnerFirst`.
    enum MenuId : int {
        First = wxID_HIGHEST + 10700,
        Open = First,
        OpenInFbide,
        Reformat,
        Terminal,
        CopyWindowsPath,
        CopyUnixPath,
        CopyName,
        ShowInBrowser,
        Reveal,
        Properties,
        OwnerFirst = First + 50,
    };

    /// `window` is the parent for message boxes.
    FileActions(Context& ctx, wxWindow* window);

    // --- Menu ------------------------------------------------------------

    /// Entries that open the file at `path`: Open, Open in FBIde, Reformat.
    void appendOpenItems(wxMenu& menu, const wxString& path) const;
    /// Open a terminal in a folder.
    void appendTerminalItem(wxMenu& menu) const;
    /// Copy Path and Show in Explorer. `showInBrowser` adds an entry that locates
    /// the path in the file browser.
    void appendPathItems(wxMenu& menu, bool showInBrowser) const;
    /// Properties, the dialog of the system for the path. Only where there is one.
    void appendPropertiesItem(wxMenu& menu) const;
    /// Run the entry `id` on `path`. False when it isn't one of ours.
    auto run(int id, const wxString& path) const -> bool;

    // --- Files -----------------------------------------------------------

    /// Open a file: in fbide when it is a supported document type, otherwise via
    /// the OS default application.
    void open(const wxString& path) const;
    /// Rename the file or folder at `path` on disk, after checking the new name
    /// and confirming a changed extension. The open project and open documents
    /// follow. Returns the new path, or "" when it was refused, cancelled or
    /// failed; the reason was shown.
    auto rename(const wxString& path, const wxString& newName) const -> wxString;
    /// Delete the file or folder at `path`: move it to the trash or, when that
    /// isn't possible and the user agrees, delete it permanently. Its documents
    /// are closed without saving, and the open project drops it. Returns false
    /// when it was refused or failed; the reason was shown.
    auto remove(const wxString& path) const -> bool;
    /// Validate a new file/dir name and check it does not collide with a
    /// sibling in `dir`. `ignorePath`, when set, is the item being renamed and
    /// is excluded from the collision check (so a no-op or case-only rename is
    /// allowed). Shows an error and returns false when rejected.
    [[nodiscard]] auto checkName(const wxString& name, const wxString& dir, const wxString& ignorePath = {}) const -> bool;
    /// As `checkName`, but only for what a name may consist of.
    [[nodiscard]] auto checkNameValid(const wxString& name) const -> bool;

    // --- Texts -----------------------------------------------------------

    /// Localized `fileBrowserContext.<key>` string with an English fallback.
    [[nodiscard]] auto text(const char* key, const wxString& fallback) const -> wxString;
    /// Show the error `text(key, fallback)`, which has a `%s` for `name`.
    void showError(const char* key, const wxString& fallback, const wxString& name) const;

private:
    /// True when `path` is a file type fbide edits directly. Drives the default
    /// open action and whether the explicit "Open in FBIde" override is offered.
    [[nodiscard]] auto isSupportedFile(const wxString& path) const -> bool;
    /// Platform label for the "reveal in file manager" entry.
    [[nodiscard]] auto revealLabel() const -> wxString;

    Context& m_ctx;
    wxWindow* m_window; ///< Parent for message boxes; owns this object.
};

} // namespace fbide

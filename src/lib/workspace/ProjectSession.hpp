//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "Project.hpp"

namespace fbide {
class Document;

/**
 * Per-project session state, persisted to the file that the project names in
 * its `session=` entry — `.fbide/session.ini` in the project folder by default.
 *
 * Records the open documents (with their editor state), the active editor tab,
 * and the project tree's expanded folders + selected node — all keyed by
 * `Node::Id`. Per-document state is delegated to `Document::setSessionAttributes`
 * / `loadSessionAttributes`, the same code the `.fbs` session uses.
 *
 * Created and owned by a persistent `Project` (an ephemeral project has none);
 * loaded when the project opens, saved shortly after a change and when the
 * project closes (see `WorkspaceManager::scheduleProjectSave`).
 */
class ProjectSession final {
public:
    NO_COPY_AND_MOVE(ProjectSession)
    using Id = Project::Node::Id;

    /// Bind to the session file at `path`; does no I/O.
    explicit ProjectSession(std::filesystem::path path);
    ~ProjectSession();

    /// Save to `path` from now on; the project's folder was renamed.
    void setPath(std::filesystem::path path) { m_path = std::move(path); }

    /// Read the file into memory (no-op when it doesn't exist).
    void load();
    /// Write the in-memory state to the file, creating its folder. Leaves the
    /// file alone when nothing changed since the last save.
    void save();

    /// Apply `doc`'s stored editor state from its `files/<node id>` group.
    /// No-op when `doc` isn't a persistent-project member.
    void applyTo(Document& doc);
    /// Capture `doc`'s editor state into its `files/<node id>` group. No-op when
    /// `doc` isn't a persistent-project member.
    void capture(Document& doc);

    /// Drop all session state for node `id` — its `files/<id>` group plus any
    /// reference in the open / expanded lists and the active / selected slots.
    /// Called when the node is removed from the project.
    void forget(Id id);

    /// The open documents, in tab order.
    void setOpenDocuments(const std::vector<Id>& ids);
    [[nodiscard]] auto openDocuments() const -> std::vector<Id>;

    /// The focused editor tab (invalid id when none).
    void setActiveDocument(Id id);
    [[nodiscard]] auto activeDocument() const -> Id;

    /// The project-tree selected node — file or folder (invalid id when none).
    void setSelectedNode(Id id);
    [[nodiscard]] auto selectedNode() const -> Id;

    /// The expanded folder nodes.
    void setExpandedFolders(const std::vector<Id>& ids);
    [[nodiscard]] auto expandedFolders() const -> std::vector<Id>;

private:
    std::filesystem::path m_path;        ///< The session file.
    std::unique_ptr<wxFileConfig> m_cfg; ///< In-memory session config.
    wxString m_savedText;                ///< What the last save wrote.
};

} // namespace fbide

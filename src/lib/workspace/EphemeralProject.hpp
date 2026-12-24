//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "ProjectBase.hpp"

namespace fbide {
class Document;

/**
 * The single, session-long project that owns every **standalone** document —
 * any file open in the IDE that isn't a member of a persistent `Project`.
 * `WorkspaceManager` creates it lazily on first use and never destroys it;
 * documents come and go inside it, so there is no per-file project churn and
 * `Document::getProject()` is never null at runtime.
 *
 * It isn't a "project" in the persistent sense — its build context
 * (capabilities, compiler-configuration dropdown) reflects the **currently
 * active** standalone document (`m_active`), so compile / run always target
 * the focused file. A non-FreeBASIC active document advertises no
 * capabilities and no build configurations. The build state itself (selected
 * configuration, last built artefact) is kept per document.
 */
class EphemeralProject final : public ProjectBase {
public:
    /// Empty container bound to the shared compiler-configuration catalog.
    explicit EphemeralProject(CompilerConfigCatalog& catalog);

    /// Out-of-line so the owned-document `unique_ptr`s see the full
    /// `Document` definition when they tear down.
    ~EphemeralProject() override;

    [[nodiscard]] auto isEphemeral() const -> bool override { return true; }

    /// No display name — standalone files aren't part of a named project.
    [[nodiscard]] auto getName() const -> const wxString& override { return emptyString; }

    /// Take ownership of a standalone document and bind it to this project.
    /// Returns the (non-owning) pointer for the caller's continued use.
    auto adopt(std::unique_ptr<Document> doc) -> Document*;

    /// Destroy a document this project owns — called when its tab closes.
    void remove(Document* doc);

    /// Give up ownership of `doc` without destroying it, so another project can
    /// take it over with its editor intact. Its build state is dropped. Returns
    /// null when `doc` isn't owned by this project.
    [[nodiscard]] auto release(const Document* doc) -> std::unique_ptr<Document>;

    /// Point the build context at the focused standalone document (or
    /// `nullptr` when the active document belongs elsewhere). Drives
    /// `getCapabilities` / `getMenuConfigurations`.
    void setActive(Document* doc);

    /// Every standalone document currently open — for enumeration / close-all.
    [[nodiscard]] auto getDocuments() const -> std::vector<Document*> override;

    /// No tree, no root constraint — standalone files move freely.
    [[nodiscard]] auto isUnderRoot(const std::filesystem::path& /*candidate*/) const -> bool override { return true; }

    /// Artefact last built from `doc` — each standalone file has its own.
    [[nodiscard]] auto getArtefact(const Document* doc) const -> std::filesystem::path override;
    void setArtefact(const Document* doc, const std::filesystem::path& path) override;

    /// Compiler-configuration slug pinned to `doc` — each standalone file has
    /// its own (empty = follow the active configuration).
    [[nodiscard]] auto getConfigurationSlug(const Document* doc) const -> std::optional<wxString> override;
    void setConfigurationSlug(const Document* doc, std::optional<wxString> slug) override;

    [[nodiscard]] auto getParameters() const -> const wxString& override { return m_parameters; }
    void setParameters(wxString parameters) override { m_parameters = std::move(parameters); }

    /// The catalog's menu-visible configurations when the active document is
    /// FreeBASIC; empty otherwise (no dropdown for a non-FB file).
    [[nodiscard]] auto getMenuConfigurations(const wxString& alwaysInclude) const
        -> std::vector<const ResolvedCompilerConfig*> override;

    /// All four capabilities when the active document is FreeBASIC, none otherwise.
    [[nodiscard]] auto getCapabilities() const -> std::uint8_t override;

private:
    /// A standalone document together with the build state that is its alone.
    struct Entry final {
        std::unique_ptr<Document> doc;         ///< The owned document.
        std::optional<wxString> configuration; ///< Pinned compiler-config slug; empty = follow active.
        std::filesystem::path artefact;        ///< Last artefact built from `doc`; empty = none yet.
    };

    /// The entry owning `doc`, or `m_entries.end()`. Compares pointers only.
    [[nodiscard]] auto find(const Document* doc) const -> std::vector<Entry>::const_iterator;
    [[nodiscard]] auto find(const Document* doc) -> std::vector<Entry>::iterator;

    inline static wxString emptyString = {};
    std::vector<Entry> m_entries; ///< Owned standalone documents, in the order they were adopted.
    Document* m_active = nullptr; ///< Focused standalone doc (build context); may be null.
    wxString m_parameters;        ///< Parameters for running any of the documents.
};

} // namespace fbide

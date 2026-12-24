//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "Document.hpp"
#include "DocumentIO.hpp"
#include "DocumentType.hpp"
#include "TextEncoding.hpp"

namespace fbide {
class Context;
class CodeTransformer;
class DocumentNotebook;
class DocumentWatcher;
class Editor;
class FileSession;
class IntellisenseService;

/**
 * Drives the open / save / close pipelines and the document notebook,
 * and brokers cross-cutting state — the shared on-type `CodeTransformer`
 * and the background `IntellisenseService`.
 *
 * Documents are **not** owned here — every `Document` belongs to a project
 * (the shared `EphemeralProject` for standalone files, a persistent
 * `Project` for project members). This class owns only the `CodeTransformer`
 * and manages editors / tabs over those documents.
 * **Owned by:** `Context`.
 * **Threading:** UI thread only. The shared `IntellisenseService` lives
 * on `WorkspaceManager` (see @ref analyses); `DocumentManager` feeds it
 * (buffers, include dirs, defines, keywords) and is the sink for its results.
 *
 * See @ref documents.
 */
class DocumentManager final : public wxEvtHandler {
public:
    NO_COPY_AND_MOVE(DocumentManager)

    /// Construct without populating any documents.
    explicit DocumentManager(Context& ctx);
    /// Out-of-line so the destructor sees the full `CodeTransformer`
    /// definition (only forward-declared in this header).
    ~DocumentManager() override;

    /// Shared on-type transformer (auto-indent + keyword case). Single
    /// instance reused across all editors — only the active editor drives
    /// it at any given moment, so a shared token buffer is safe.
    [[nodiscard]] auto getCodeTransformer() -> CodeTransformer& { return *m_codeTransformer; }

    /// Create a new empty document and add it as a tab.
    auto newFile(DocumentType type = DocumentType::FreeBASIC) -> Document&;

    /// Open a standalone document file: dedup against open tabs, create the
    /// `Document` (owned by the shared ephemeral project) plus its editor, and
    /// load the content. Session (`.fbs`) / project (`.fbp`) files are routed
    /// elsewhere by `WorkspaceManager::openFile` before reaching here. Returns
    /// the document, or nullptr on failure. `state`, if given, holds the
    /// attributes a session stored for the file (group already selected).
    auto openDocument(const std::filesystem::path& filePath, const wxConfigBase* state = nullptr) -> Document*;

    /// Ensure `doc` has an editor + tab and focus it: if already open, select
    /// its tab; otherwise create the editor, load its on-disk content (for
    /// saved documents), set the type-change sink, and add the tab. The shared
    /// path for double-clicking a project file and reopening a project member.
    /// Returns false, without a tab, when the file of `doc` can't be read.
    auto openEditorFor(Document& doc) -> bool;

    /// Hand the open document `doc`, which is a standalone one or in another project,
    /// over to `project` as the document of its file `node`. The tab stays as it is,
    /// unsaved edits included. A file without unsaved edits is read again if the
    /// project stores another encoding for it.
    void moveToProject(Document& doc, Project& project, Project::Node& node);

    /// Give the open document `doc`, which has no unsaved changes, the type, encoding and
    /// line endings of `stored`, as if the file was opened with them now.
    void applyFileOptions(Document& doc, const Document& stored);

    /// Tear down `doc`'s editor + tab *without* destroying the document or
    /// running the close dispatch — used when closing a persistent project,
    /// whose nodes still own the documents (`WorkspaceManager::closeProject`).
    void closeEditor(Document& doc);

    /// Resolve and open an `#include` path requested from `origin`.
    /// Search order mirrors fbc's: the `origin` file's directory, then the
    /// `-i` directories from its active configuration's compile command,
    /// then that configuration's compiler `inc/` folder, then the current
    /// working directory as a fallback.
    /// Returns the opened document, or nullptr if the file cannot be found.
    auto openInclude(const Document& origin, const wxString& includePath) -> Document*;

    /// Build and show the editor's right-click context menu (standard edit
    /// actions plus Go to Definition / Declaration for the symbol under the
    /// click). Delegated here from `Editor` for command + navigation context.
    void showEditorContextMenu(Editor& editor, const wxPoint& screenPos);

    /// Save a document. Shows save dialog if untitled. Returns false if cancelled.
    auto saveFile(Document& doc) -> bool;

    /// Save a document with a new name. Returns false if cancelled.
    /// May reload another open document if its on-disk file is overwritten.
    auto saveFileAs(Document& doc) -> bool;

    /// Save all modified documents. Returns false if any save was cancelled.
    auto saveAllFiles() -> bool;

    /// Save those of `docs` that are modified. Returns false, leaving the rest
    /// unsaved, if a save fails or is cancelled.
    auto saveFiles(const std::vector<Document*>& docs) -> bool;

    /// Close a document. Returns false if user cancelled (unsaved changes).
    auto closeFile(Document& doc) -> bool;

    /// Ask about the unsaved changes of each of `docs`, then save those that the
    /// user wants to keep. Closes nothing. Returns false when the user cancelled,
    /// in which case nothing was saved either, or when a save failed.
    auto confirmClose(const std::vector<Document*>& docs) -> bool;

    /// Close `docs` once `confirmClose` agrees. Returns false if it doesn't, with
    /// every tab still open.
    auto closeFiles(const std::vector<Document*>& docs) -> bool;

    /// Close a document without asking. Its unsaved changes are lost.
    void discardFile(Document& doc);

    /// Close all documents. Returns false, with every tab still open, if the user
    /// cancelled.
    auto closeAllFiles() -> bool;

    /// Close every document except `keep`. Returns false, with every tab still
    /// open, if the user cancelled.
    auto closeOtherFiles(const Document& keep) -> bool;

    /// Two-phase init — `UIManager::createLayout` calls this once the
    /// main frame exists. Constructs the `DocumentNotebook` widget
    /// (wx-parented to `parent`, owned by the wx tree) and stashes
    /// the non-owning pointer for subsequent `notebook()` lookups.
    /// Returns a reference so the caller can dock the new widget
    /// without a follow-up lookup.
    auto createNotebook(wxWindow* parent) -> DocumentNotebook&;

    /// The document tab strip. Must be called after `createNotebook`.
    [[nodiscard]] auto notebook() -> DocumentNotebook& { return *m_notebook; }
    /// Const overload of `notebook`.
    [[nodiscard]] auto notebook() const -> const DocumentNotebook& { return *m_notebook; }

    /// Refresh enable/disable state of edit commands (Undo, Redo, Cut, Copy,
    /// Paste, SelectAll) from the active editor. Called whenever the editor
    /// state may have changed (focus, modification, selection).
    void syncEditCommands();

    /// Submit a snapshot for background intellisense parsing. Latest-wins:
    /// any pending submission for any document is replaced. Result lands
    /// asynchronously via EVT_INTELLISENSE_RESULT.
    void submitIntellisense(Document* doc, std::string content);

    /// Request worker-generated completion candidates for `doc` at caret byte
    /// offset `pos`, filtered by `prefix` and capped at `maxItems`. The result
    /// arrives via EVT_INTELLISENSE_COMPLETION and is routed to `doc`'s editor.
    void requestCompletion(Document* doc, int pos, std::string prefix, std::size_t seq, int maxItems);

    /// Rebuild the keyword completion list from the current settings and push it
    /// to the intellisense worker (the lowest-priority completion bucket). The
    /// keyword groups are global, not per-editor, so this runs once at startup and
    /// once per settings change — not per open editor. Redundant pushes (groups
    /// unchanged) are skipped.
    void rebuildKeywordCompletions();

    /// Remove `doc` from the intellisense include graph (collecting orphaned
    /// includes). Called from `closeFile` before erasing the document.
    void closeDocumentIntellisense(const Document* doc);

    /// Re-read and re-parse a tracked `#include` file that changed on disk while
    /// not open in a tab. Called by `DocumentWatcher`.
    void reparseInclude(const std::filesystem::path& path);

    /// Recompute the intellisense per-configuration inputs from every open
    /// FreeBASIC document: the `#include` search dirs (the union of each config's
    /// `-i` dirs — relative ones anchored to the document's folder or its project —
    /// plus the compiler's stock `inc/`) and the preprocessor define set (each
    /// compiler's built-in `__FB_*` macros plus `-d` command-line defines). Each is
    /// pushed to the worker only when it changes, re-resolving / re-parsing all
    /// open documents. Called again when a compiler that wasn't known before has told
    /// its macros. Call after a change to a compiler configuration, or to the
    /// settings or target of the project.
    void refreshIntellisenseConfig();

    /// Handle quit request. Prompts for unsaved docs. Returns true if safe to quit.
    /// If user chooses to save, saves all then returns true.
    /// If user cancels, returns false.
    auto prepareToQuit() -> bool;

    /// Reload a document from disk forcing the given encoding. Prompts to
    /// discard unsaved changes. On success the document's encoding is set
    /// to `encoding` (not re-detected).
    void reloadWithEncoding(Document& doc, TextEncoding encoding);

    /// Reload a document from disk with auto-detected encoding/EOL — same
    /// pipeline as initial open. Prompts the user when the document has
    /// unsaved changes (cancel preserves the buffer).
    void reloadFromDisk(Document& doc);

    /// Reload a document's buffer from disk unconditionally (no prompt),
    /// preserving the caret + scroll position. Used by the silent auto-reload
    /// path and the conflict info bar's Reload action. When `keepUndo` is true
    /// the replacement is one undoable step (instead of clearing undo history)
    /// so the user can undo the reload and recover their discarded changes.
    void applyReload(Document& doc, bool keepUndo = false);

    /// Re-read the `editor.autoReload` setting and start/stop the watcher.
    /// Called from the settings-apply path.
    void refreshAutoReload();

    /// Release the external-file watcher. Call on frame close, while the event
    /// loop is still alive — destroying a wxFileSystemWatcher during late app
    /// teardown faults on its event source.
    void shutdownWatcher();

    /// Surface a document's deferred external-change bar now that it is the
    /// active tab. No-op when nothing is pending.
    void flushExternalPending(Document& doc);

    /// Rename or move the file or folder at `oldPath` to `newPath` by calling
    /// `rename`, which returns whether it worked. The open documents at or under
    /// `oldPath` follow, keeping the watcher and the tabs in sync. Returns the
    /// result of `rename`.
    auto relocate(
        const std::filesystem::path& oldPath, const std::filesystem::path& newPath, const std::function<bool()>& rename
    ) -> bool;

    /// Delete the file or folder at `path` by calling `erase`, which returns
    /// whether it worked. If so, close the open documents at or under `path`
    /// without asking to save them. Returns the result of `erase`.
    auto deletePath(const std::filesystem::path& path, const std::function<bool()>& erase) -> bool;

    // -----------------------------------------------------------------------
    // Sessions — one active session at a time, owned here. The active session
    // is auto-updated (open documents written back) on close and on quit.
    // -----------------------------------------------------------------------

    /// True while a session is active.
    [[nodiscard]] auto hasSession() const -> bool { return m_session != nullptr; }

    /// Get session pointer, if one exists
    [[nodiscard]] auto getSession() const -> FileSession* { return m_session.get(); }

    /// New Session: prompt for a `.fbs` path and activate a session there from
    /// the open documents (replacing any previous one). The file is written when
    /// the session is closed or the app quits.
    void newSession();
    /// Save Session As: prompt for a new `.fbs` path. Saving over the current
    /// file is a plain save; otherwise the old session is saved + closed (its
    /// file kept), a fresh session is started at the new file from the same open
    /// documents and added to the recent-files list — leaving both files on disk.
    /// No-op when no session is active.
    void saveSessionAs();
    /// Close Session: save the active session and deactivate it, leaving the
    /// open documents untouched. No-op when no session is active.
    void closeSession();
    /// Start a session bound to `path` (dropping any previous one, which saves
    /// it): constructs a FileSession and loads it — opening the session's
    /// documents when the file exists. Used by New/Load Session and the restart
    /// handoff. Returns the now-active session.
    auto startSession(const wxString& path) -> FileSession*;

    /// Refresh just a document's tab text (e.g. its `[*]` dirty marker),
    /// without touching the window title — safe for a non-active document.
    void refreshTabTitle(const Document& doc) const;

    /// Get currently active document (selected tab), or nullptr if none.
    [[nodiscard]] auto getActive() const -> Document*;

    /// Set documents' editor to be currently active editive one
    void setActive(Document* document);

    /// Number of open documents (tabs).
    [[nodiscard]] auto getCount() const -> size_t;

    /// The open documents (those with an editor/tab), in left-to-right tab order.
    [[nodiscard]] auto documentsInTabOrder() const -> std::vector<Document*>;

    /// Find document by file path. Returns nullptr if not found.
    [[nodiscard]] auto findByPath(const wxString& path) const -> Document*;

    /// fs::path overload — used by internal callers that already operate
    /// on `std::filesystem::path`. Identical semantics to the `wxString`
    /// overload but skips one round-trip conversion.
    [[nodiscard]] auto findByPath(const std::filesystem::path& path) const -> Document*;

    /// Get number of modified documents.
    [[nodiscard]] auto getModifiedCount() const -> size_t;

    /// Update the tab title for the active document.
    void updateActiveTabTitle() const;

    /// Check if a document pointer is still valid (not closed).
    [[nodiscard]] auto contains(const Document* doc) const -> bool;

    /// Find document by its editor widget.
    [[nodiscard]] auto findByEditor(const wxWindow* editor) const -> Document*;

    /// Show or hide the minimap on every open document.
    void setMinimapVisible(bool visible);

private:
    /// Config-derived default encoding used for freshly opened files.
    [[nodiscard]] auto defaultEncoding() const -> TextEncoding;

    /// Refresh the tab text + frame title for `doc`. Combined helper
    /// because the historical `updateTabTitle` did both; preserved as
    /// one entry point so callers don't have to re-derive the title
    /// derivation rule.
    void refreshTitleFor(const Document& doc) const;

    /// When the saved file is a loaded IDE config (theme / shortcuts /
    /// keywords / etc.), prompt the user to restart FBIde so the
    /// changes take effect. Mirrors the language-change restart flow.
    void promptRestartIfConfig(const std::filesystem::path& path) const;

    /// Side-effect bundle fired when a document's type changes —
    /// EVT_DOCUMENT_TYPE_CHANGED handler. Submits / cancels
    /// intellisense and refreshes the sidebar so the document model
    /// can stay agnostic about who's listening.
    void onDocumentTypeChanged(DocumentTypeChangedEvent& event);

    /// Surface a `DocumentIO::SaveResult` failure as a localised message in
    /// `doc`'s info bar. `detail` is the OS reason for an I/O error, if known.
    void reportSaveFailure(Document& doc, DocumentIO::SaveResult result, const wxString& detail) const;

    /// The shared background worker, owned by `WorkspaceManager`. Not usable
    /// from this class's constructor — the workspace is built afterwards.
    [[nodiscard]] auto intellisense() const -> IntellisenseService&;

    /// Push loaded text into `doc`'s editor, applying `eol` (sets STC's
    /// EOL mode and converts existing line endings to match). Suppresses
    /// on-type transforms during the SetText and clears the undo buffer.
    /// Used by `openFile`, `reloadWithEncoding`, and `reloadFromDisk` —
    /// each picks the EOL appropriate to its intent (loaded vs. existing).
    void loadFile(Document& doc, const wxString& text, EolMode eol) const;

    /// Intellisense result delivery (worker thread → UI thread).
    void onIntellisenseResult(wxThreadEvent& event);

    /// Completion-candidate delivery (worker thread → UI thread); routes to the
    /// owning document's editor, which decides whether to show the popup.
    void onIntellisenseCompletion(wxThreadEvent& event);

    /// Tracked closed-include set delivery (worker thread → UI thread);
    /// reconciles the document watcher's include watches.
    void onIntellisenseTrackedFiles(wxThreadEvent& event);

    /// What fbc uses to read a file besides the file itself.
    struct CompilerInputs final {
        /// Where it looks for an `#include`, in order, after the folder of the file.
        std::vector<std::filesystem::path> includeDirs;
        /// The names it defines, for its system and with -d. Lowercased.
        std::unordered_set<std::string> defines;
    };
    /// The inputs for `doc` in a build of it, or of the project it belongs to.
    [[nodiscard]] auto compilerInputs(const Document& doc) const -> CompilerInputs;

    /// Open `path` (or the active document when empty) and move the caret to
    /// `line` — the navigation target of Go to Definition / Declaration.
    void goToLocation(const std::filesystem::path& path, int line);

    Context& m_ctx;                                     ///< Application context.
    Unowned<DocumentNotebook> m_notebook;               ///< Tab strip — wx-parented to the frame; created by `createNotebook`.
    std::unique_ptr<CodeTransformer> m_codeTransformer; ///< Shared on-type transformer.
    /// External-file watcher (auto-reload). Declared after `m_codeTransformer`
    /// so it tears down first — it stops watching before the documents its
    /// callbacks touch are released.
    std::unique_ptr<DocumentWatcher> m_watcher;
    std::vector<std::filesystem::path> m_includeSearchDirs; ///< Last include search dirs pushed to intellisense.
    std::unordered_set<std::string> m_intellisenseDefines;  ///< Last define set pushed to intellisense.
    std::vector<wxString> m_pushedKeywords; ///< Last keyword set pushed to the worker; skips redundant pushes.

    /// The active session, or null when none. Owns the `.fbs` lifetime:
    /// constructing it activates a session, resetting it writes the open
    /// documents back (its destructor saves). `prepareToQuit` always resets it
    /// — by the time this object is destroyed the documents (owned by
    /// `WorkspaceManager`) are already gone.
    std::unique_ptr<FileSession> m_session;
};

} // namespace fbide

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "DocumentManager.hpp"
#include "Document.hpp"
#include "DocumentIO.hpp"
#include "DocumentNotebook.hpp"
#include "DocumentPath.hpp"
#include "DocumentWatcher.hpp"
#include "FileSession.hpp"
#include "analyses/intellisense/IntellisenseService.hpp"
#include "app/App.hpp"
#include "app/Context.hpp"
#include "command/CommandId.hpp"
#include "command/CommandManager.hpp"
#include "compiler/CompileCommand.hpp"
#include "compiler/CompilerConfigCatalog.hpp"
#include "compiler/CompilerManager.hpp"
#include "config/ConfigManager.hpp"
#include "config/FileHistory.hpp"
#include "config/ThemeCategory.hpp"
#include "editor/CodeTransformer.hpp"
#include "editor/Editor.hpp"
#include "editor/EditorPanel.hpp"
#include "sidebar/SideBarManager.hpp"
#include "ui/UIManager.hpp"
#include "workspace/EphemeralProject.hpp"
#include "workspace/WorkspaceManager.hpp"
using namespace fbide;

namespace {
constexpr auto SESSION_EXT = "fbs";

/// Editor context-menu ids. Clear of the command, external-link and other
/// popup-menu id ranges.
constexpr int kGoToDefinitionId = wxID_HIGHEST + 10600;
constexpr int kGoToDeclarationId = wxID_HIGHEST + 10601;

// Lexical path comparison for matching open documents to a path just renamed
// or deleted in the IDE. std::filesystem::equivalent can't be used here: after
// the operation the document's current (old) path no longer exists.
auto normForCompare(const std::filesystem::path& path) -> wxString {
    wxString str = toWxString(path);
    while (str.length() > 1 && (str.Last() == '\\' || str.Last() == '/')) {
        str.RemoveLast();
    }
    return wxFileName::IsCaseSensitive() ? str : str.Lower();
}

auto samePath(const std::filesystem::path& lhs, const std::filesystem::path& rhs) -> bool {
    return normForCompare(lhs) == normForCompare(rhs);
}

auto underPath(const std::filesystem::path& child, const std::filesystem::path& parent) -> bool {
    // Strictly nested: child begins with "parent<sep>". normForCompare yields
    // native separators, so a single wxFILE_SEP_PATH check suffices.
    return normForCompare(child).StartsWith(normForCompare(parent) + wxFILE_SEP_PATH);
}

/// File dialog → the session path to save to, or empty when cancelled.
auto promptSaveSessionPath(Context& ctx, const wxString& defaultName) -> wxString {
    wxFileDialog dlg(
        ctx.getUIManager().getMainFrame(),
        ctx.tr("files.sessionSaveTitle"),
        "", defaultName,
        ctx.getConfigManager().filePattern("session"),
        wxFD_SAVE | wxFD_OVERWRITE_PROMPT
    );
    return dlg.ShowModal() == wxID_OK ? dlg.GetPath() : wxString {};
}
} // namespace

// NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init,hicpp-member-init)
DocumentManager::DocumentManager(Context& ctx)
: m_ctx(ctx)
, m_codeTransformer(std::make_unique<CodeTransformer>(ctx.getConfigManager()))
, m_watcher(std::make_unique<DocumentWatcher>(ctx)) {
    Bind(EVT_INTELLISENSE_RESULT, &DocumentManager::onIntellisenseResult, this);
    Bind(EVT_INTELLISENSE_TRACKED_FILES, &DocumentManager::onIntellisenseTrackedFiles, this);
    Bind(EVT_INTELLISENSE_COMPLETION, &DocumentManager::onIntellisenseCompletion, this);
    Bind(EVT_DOCUMENT_TYPE_CHANGED, &DocumentManager::onDocumentTypeChanged, this);
}

DocumentManager::~DocumentManager() = default;

auto DocumentManager::createNotebook(wxWindow* parent) -> DocumentNotebook& {
    m_notebook = make_unowned<DocumentNotebook>(parent, m_ctx);
    // Defer the watcher's first start until the event loop is running:
    // createNotebook runs during OnInit, and wxFileSystemWatcher wants a live
    // loop. applyConfig() enumerates the open documents, so any restored by the
    // session are registered when it fires.
    CallAfter([this] { m_watcher->applyConfig(); });
    // Seed the worker with the keyword completion set; refreshed on settings
    // change via UIManager::updateSettings. Not done in the constructor — the
    // WorkspaceManager owning the worker is built after this object.
    rebuildKeywordCompletions();
    return *m_notebook;
}

auto DocumentManager::intellisense() const -> IntellisenseService& {
    return m_ctx.getWorkspaceManager().getIntellisense();
}

auto DocumentManager::defaultEncoding() const -> TextEncoding {
    const auto& editor = m_ctx.getConfigManager().config().at("editor");
    const auto key = editor.get_or("encoding", "UTF-8");
    return TextEncoding::parse(key.ToStdString()).value_or(TextEncoding::UTF8);
}

auto DocumentManager::defaultEolMode() const -> EolMode {
    const auto& editor = m_ctx.getConfigManager().config().at("editor");
    const auto key = editor.get_or("eolMode", "LF");
    return EolMode::parse(key.ToStdString()).value_or(EolMode::LF);
}

// ---------------------------------------------------------------------------
// File handling
// ---------------------------------------------------------------------------

auto DocumentManager::newFile(DocumentType type) -> Document& {
    // The shared ephemeral project owns the document; we create its editor.
    auto doc = std::make_unique<Document>(m_ctx.getConfigManager(), type, nullptr);
    auto* ptr = m_ctx.getWorkspaceManager().adoptStandalone(std::move(doc));
    openEditorFor(*ptr);
    return *ptr;
}

auto DocumentManager::openInclude(const Document& origin, const wxString& includePath) -> Document* {
    if (includePath.empty()) {
        return nullptr;
    }

    const auto tryOpen = [this](const std::filesystem::path& candidate) -> Document* {
        if (candidate.empty()) {
            return nullptr;
        }
        const auto full = canonicalizePath(candidate);
        std::error_code ec;
        if (!std::filesystem::exists(full, ec)) {
            return nullptr;
        }
        return openDocument(full);
    };

    const auto req = toFsPath(includePath);
    if (req.is_absolute()) {
        return tryOpen(req);
    }

    // The origin document's active compiler configuration supplies both
    // the -i search dirs (its compile command) and the stock inc/ folder
    // (its fbc binary) — the same compiler a build of this document uses.
    const auto* originProject = origin.getProject();
    const auto& cfg = originProject != nullptr
                        ? originProject->getCompilerConfig(origin)
                        : m_ctx.getCompilerManager().catalog().resolveByPinnedSlug(std::nullopt);

    // Search order mirrors fbc's own resolution of `#include "..."`:
    //   1. the source file's folder,
    //   2. the -i directories,
    //   3. the compiler's default inc/,
    // with the current working directory as a final FBIde-only fallback.

    // 1. Relative to the source file's folder.
    if (!origin.isNew()) {
        if (auto* doc = tryOpen(origin.getFilePath().parent_path() / req)) {
            return doc;
        }
    }

    // 2. Directories passed to fbc via -i in the compile command. fbc
    //    resolves relative ones against its working directory (the source
    //    file's folder), so do the same; absolute ones apply even to an
    //    unsaved document.
    for (auto dir : CompileCommand::extractIncludePaths(cfg.compileCommand)) {
        if (dir.is_relative()) {
            if (origin.isNew()) {
                continue; // no source folder to anchor a relative -i path
            }
            dir = origin.getFilePath().parent_path() / dir;
        }
        if (auto* doc = tryOpen(dir / req)) {
            return doc;
        }
    }

    // 3. Compiler `inc/` folder: <dir-of-fbc>/inc/<path>.
    if (!cfg.path.empty()) {
        auto fbc = cfg.path;
        if (fbc.is_relative()) {
            fbc = m_ctx.getConfigManager().getAppDir() / fbc;
        }
        if (auto* doc = tryOpen(fbc.parent_path() / "inc" / req)) {
            return doc;
        }
    }

    // 4. Current working directory.
    {
        std::error_code ec;
        const auto cwd = std::filesystem::current_path(ec);
        if (!ec) {
            if (auto* doc = tryOpen(cwd / req)) {
                return doc;
            }
        }
    }

    return nullptr;
}

auto DocumentManager::openDocument(const std::filesystem::path& filePath, const wxConfigBase* state) -> Document* {
    std::error_code ec;
    if (!std::filesystem::exists(filePath, ec)) {
        return nullptr;
    }

    // Canonicalize once at entry — fixes duplicate-tab bug on case-insensitive
    // filesystems (macOS/Windows: `fbgfx.bi` vs `FBGFX.bi`), resolves symlinks,
    // and ensures the stored path is identity-comparable for findByPath.
    const auto canonical = canonicalizePath(filePath);

    // Already known (open tab, or a member of the open persistent project) —
    // focus it, creating its editor if needed.
    if (auto* existing = findByPath(canonical)) {
        openEditorFor(*existing);
        return existing;
    }

    // Verify it reads before creating anything — no empty tab on failure.
    if (!DocumentIO::load(canonical, defaultEncoding(), defaultEolMode()).has_value()) {
        wxLogError(m_ctx.tr("messages.loadFailed"), toWxString(canonical));
        return nullptr;
    }

    // Standalone document, owned by the shared ephemeral project.
    auto doc = std::make_unique<Document>(m_ctx.getConfigManager(), m_ctx.getConfigManager().documentTypeForPath(canonical), nullptr);
    doc->setFilePath(canonical);
    if (state != nullptr) {
        doc->loadSessionAttributes(*state, SessionScope::Project);
    }
    auto* ptr = m_ctx.getWorkspaceManager().adoptStandalone(std::move(doc));
    m_ctx.getFileHistory().addFile(canonical);
    openEditorFor(*ptr);
    return ptr;
}

void DocumentManager::openEditorFor(Document& doc) {
    // Already open — just focus its tab.
    if (doc.hasView()) {
        m_notebook->selectDocument(doc);
        return;
    }

    const auto thaw = m_ctx.getUIManager().freeze();
    make_unowned<EditorPanel>(m_notebook.get(), m_ctx, doc.getType(), doc); // attaches the editor view
    doc.setSink(this);

    // Populate from disk for a saved document; untitled documents start empty.
    wxString content;
    if (!doc.isNew()) {
        // The document starts out with the default encoding and EOL, or with
        // those stored in its project or session.
        if (const auto loaded = DocumentIO::load(doc.getFilePath(), doc.getEncoding(), doc.getEolMode())) {
            loadFile(doc, loaded->text, loaded->eolMode);
            doc.setEncoding(loaded->encoding);
            doc.setEolMode(loaded->eolMode);
            doc.markSaved();
            doc.updateModTime();
            content = loaded->text;
        } else {
            wxLogError(m_ctx.tr("messages.loadFailed"), toWxString(doc.getFilePath()));
        }
    }

    m_watcher->addDocument(doc); // watch the file's directory for external changes
    m_notebook->addPage(doc, true);
    // Restore any saved per-document session state (project members only;
    // a no-op for standalone documents).
    m_ctx.getWorkspaceManager().applyDocumentSession(doc);
    if (doc.getType() == DocumentType::FreeBASIC) {
        submitIntellisense(&doc, content.utf8_string());
    }
}

void DocumentManager::moveToProject(Document& doc, Project& project, Project::Node& node) {
    // The project may spell the path differently (case, symlink), and watches
    // are keyed by path: drop the old one before the document switches over.
    m_watcher->removeDocument(doc);
    const auto stored = node.document()->getEncoding();
    project.adoptDocument(&node, m_ctx.getWorkspaceManager().ephemeral().release(&doc));
    m_watcher->addDocument(doc);

    if (stored == defaultEncoding() || stored == doc.getEncoding() || doc.isModified()) {
        return;
    }
    const auto loaded = DocumentIO::load(doc.getFilePath(), stored, doc.getEolMode());
    if (loaded.has_value() && loaded->encoding != doc.getEncoding()) {
        doc.setEncoding(loaded->encoding);
        applyReload(doc);
    }
}

void DocumentManager::closeEditor(Document& doc) {
    m_watcher->removeDocument(doc); // stop watching before the editor/path goes away
    m_notebook->removePage(doc);    // destroys the EditorPanel → doc.detachView()
    doc.setSink(nullptr);           // an editor-less document fires no type-change events
    doc.setSymbols(nullptr, {});    // symbols describe the open buffer — re-parsed on reopen
}

void DocumentManager::reportSaveFailure(Document& doc, const DocumentIO::SaveResult result, const wxString& detail) const {
    wxString message;
    if (result == DocumentIO::SaveResult::EncodingError) {
        message = wxString::Format(m_ctx.tr("messages.saveEncodingError"), doc.getEncoding().toString().data());
    } else { // IOError — append the OS reason (e.g. "Permission denied") when known.
        message = m_ctx.tr("messages.saveIoError");
        if (!detail.IsEmpty()) {
            message += " " + detail;
        }
    }
    doc.showSaveError(message);
}

void DocumentManager::loadFile(Document& doc, const wxString& text, const EolMode eol) const {
    auto* editor = doc.getEditor();
    const auto stcEol = eol.toStc();
    editor->disableTransforms(true);
    editor->SetText(text);
    editor->disableTransforms(false);
    editor->SetEOLMode(stcEol);
    editor->ConvertEOLs(stcEol);
    editor->EmptyUndoBuffer();
}

void DocumentManager::reloadWithEncoding(Document& doc, const TextEncoding encoding) {
    if (doc.isNew()) {
        return;
    }

    if (doc.isModified()) {
        const auto result = wxMessageBox(
            m_ctx.tr("messages.reloadDiscardChanges"),
            m_ctx.tr("messages.reloadTitle"),
            wxYES_NO | wxICON_QUESTION,
            m_ctx.getUIManager().getMainFrame()
        );
        if (result != wxYES) {
            return;
        }
    }

    const auto loaded = DocumentIO::loadWithEncoding(doc.getFilePath(), encoding, doc.getEolMode());
    if (!loaded.has_value()) {
        wxLogError("%s", m_ctx.tr("messages.reloadFailed"));
        return;
    }

    loadFile(doc, loaded->text, loaded->eolMode);
    doc.setEncoding(encoding);
    doc.setEolMode(loaded->eolMode);
    doc.markSaved();
    doc.updateModTime();
    refreshTitleFor(doc);
    doc.getEditor()->updateStatusBar();
    m_ctx.getWorkspaceManager().persistProjectFile(doc); // the encoding is project data
}

auto DocumentManager::saveFile(Document& doc) -> bool {
    if (doc.isNew()) {
        return saveFileAs(doc);
    }

    // Detect external modification: file changed on disk since we loaded
    // (or last saved) it. Prompt before clobbering the on-disk version.
    if (doc.checkExternalChange()) {
        const auto result = wxMessageBox(
            m_ctx.tr("messages.externalChangeOverwrite"),
            m_ctx.tr("messages.externalChangeTitle"),
            wxYES_NO | wxICON_EXCLAMATION,
            m_ctx.getUIManager().getMainFrame()
        );
        if (result != wxYES) {
            return false;
        }
    }

    wxString ioDetail;
    const auto result = DocumentIO::save(doc.getFilePath(), doc.getEditor()->GetText(), doc.getEncoding(), doc.getEolMode(), &ioDetail);
    if (result != DocumentIO::SaveResult::Success) {
        reportSaveFailure(doc, result, ioDetail);
        return false;
    }

    doc.markSaved();
    doc.updateModTime();
    doc.dismissExternalNotification(); // a save resolves any external-change bar
    doc.dismissSaveError();            // and clears a prior failed-save bar
    refreshTitleFor(doc);
    m_ctx.getWorkspaceManager().persistProjectFile(doc); // encoding and line ends are project data
    promptRestartIfConfig(doc.getFilePath());
    return true;
}

auto DocumentManager::saveFileAs(Document& doc) -> bool {
    auto& cfg = m_ctx.getConfigManager();

    // Preselect the filter from the document's type override (the
    // status-bar language menu); default to FreeBASIC otherwise. An
    // override whose type has no configured `[filePatterns]` entry
    // is ignored so the dialog still ships a usable filter.
    std::string_view typeKey = "freebasic";
    if (doc.isTypeOverridden()) {
        const auto overrideKey = documentTypeKey(doc.getType());
        const wxString patternKey = wxString::FromAscii(overrideKey.data(), overrideKey.size());
        if (!cfg.config().at("filePatterns").get_or(patternKey, "").IsEmpty()) {
            typeKey = overrideKey;
        }
    }
    const auto filter = cfg.filePatterns({ typeKey, "all" });

    // Default filename for a new document — derive the extension from
    // the resolved type's first glob entry so an HTML-overridden new
    // doc seeds with ".html", a FreeBASIC one with ".bas", etc.
    const auto defaultName = [&] -> wxString {
        if (!doc.isNew()) {
            return toWxString(doc.getFilePath().filename());
        }
        const wxString key = wxString::FromAscii(typeKey.data(), typeKey.size());
        wxString glob = cfg.config().at("filePatterns").get_or(key, "");
        glob = glob.BeforeFirst(';'); // "*.bas;*.bi" → "*.bas"
        if (glob.StartsWith("*")) {
            glob = glob.Mid(1); // "*.bas" → ".bas"
        }
        return glob;
    }();

    wxFileDialog dlg(
        m_ctx.getUIManager().getMainFrame(),
        m_ctx.tr("files.saveTitle"),
        "",
        defaultName,
        filter,
        wxFD_SAVE | wxFD_OVERWRITE_PROMPT
    );
    dlg.SetFilterIndex(0); // default to the document's type filter (FreeBASIC for new docs), not All files

    if (dlg.ShowModal() != wxID_OK) {
        return false;
    }

    const auto newPath = canonicalizePath(toFsPath(dlg.GetPath()));

    // Persistent projects keep all members under their root — Save As
    // to outside the project folder is a user error. Ephemeral projects
    // accept any path (their root follows the file).
    if (const auto* project = doc.getProject(); project != nullptr && !project->isUnderRoot(newPath)) {
        wxMessageBox(
            m_ctx.tr("messages.saveOutOfTreeMessage"),
            m_ctx.tr("messages.saveOutOfTreeTitle"),
            wxOK | wxICON_EXCLAMATION,
            m_ctx.getUIManager().getMainFrame()
        );
        return false;
    }

    // Guard against overwriting a file that is already loaded in another
    // tab — the on-disk content would diverge from the open buffer.
    auto* clash = findByPath(newPath);
    if (clash != nullptr && !clash->hasView()) {
        clash = nullptr; // a project file without a tab — no buffer to diverge
    }
    if (clash != nullptr && clash != &doc) {
        const auto answer = wxMessageBox(
            m_ctx.tr("messages.saveOverwriteOpenMessage"),
            m_ctx.tr("messages.saveOverwriteOpenTitle"),
            wxYES_NO | wxICON_EXCLAMATION,
            m_ctx.getUIManager().getMainFrame()
        );
        if (answer != wxYES) {
            return false;
        }
    }

    wxString ioDetail;
    const auto result = DocumentIO::save(newPath, doc.getEditor()->GetText(), doc.getEncoding(), doc.getEolMode(), &ioDetail);
    if (result != DocumentIO::SaveResult::Success) {
        reportSaveFailure(doc, result, ioDetail);
        return false;
    }

    // Close any clashing tab BEFORE retargeting `doc`: a persistent project
    // replaces the clashing document's node with ours, which needs its editor
    // gone, and a standalone one is destroyed with its tab.
    if (clash != nullptr && clash != &doc) {
        clash->markSaved();
        closeFile(*clash);
    }
    // A project may store another encoding for this file; it has ours now.
    if (auto* member = findByPath(newPath); member != nullptr && member != &doc) {
        member->setEncoding(doc.getEncoding());
        member->setEolMode(doc.getEolMode());
        member->markSaved();
    }

    // Re-point the watcher: drop the old directory (no-op when the document
    // was untitled) before the path changes, re-register the new one after.
    m_watcher->removeDocument(doc);
    doc.setFilePath(newPath);
    doc.markSaved();
    doc.updateModTime();
    doc.dismissExternalNotification(); // a save resolves any external-change bar
    doc.dismissSaveError();            // and clears a prior failed-save bar
    m_watcher->addDocument(doc);
    // A standalone document may just have been saved over a project file.
    m_ctx.getWorkspaceManager().claimOpenDocuments();
    m_ctx.getWorkspaceManager().persistProjectFile(doc);
    refreshTitleFor(doc);
    promptRestartIfConfig(newPath);
    return true;
}

void DocumentManager::reloadFromDisk(Document& doc) {
    if (doc.isNew()) {
        return;
    }
    std::error_code ec;
    if (!std::filesystem::exists(doc.getFilePath(), ec)) {
        wxLogError("%s", m_ctx.tr("messages.reloadFailed"));
        return;
    }

    if (doc.isModified()) {
        const auto result = wxMessageBox(
            m_ctx.tr("messages.reloadDiscardChanges"),
            m_ctx.tr("messages.reloadTitle"),
            wxYES_NO | wxICON_QUESTION,
            m_ctx.getUIManager().getMainFrame()
        );
        if (result != wxYES) {
            return;
        }
    }

    applyReload(doc);
}

void DocumentManager::applyReload(Document& doc, const bool keepUndo) {
    if (doc.isNew()) {
        return;
    }
    // Reload using the document's currently-active encoding + EOL — the user
    // already chose them (or they were detected at first load), so re-detecting
    // on reload would reset their choice unexpectedly.
    const auto loaded = DocumentIO::loadWithEncoding(doc.getFilePath(), doc.getEncoding(), doc.getEolMode());
    if (!loaded.has_value()) {
        wxLogError("%s", m_ctx.tr("messages.reloadFailed"));
        return;
    }

    // Preserve the caret + scroll position so a silent (clean-buffer)
    // auto-reload doesn't jump the user to the top of the file.
    auto* editor = doc.getEditor();
    const int caret = editor->GetCurrentPos();
    const int firstVisible = editor->GetFirstVisibleLine();

    // Keep the document's existing EOL — convert the loaded text to match it so
    // the editor stays in the user-chosen line-ending mode. When keeping undo,
    // group the text + EOL changes into one action so a single Undo restores
    // the user's discarded version.
    const auto eol = doc.getEolMode().toStc();
    if (keepUndo) {
        editor->BeginUndoAction();
    }
    editor->disableTransforms(true);
    editor->SetText(loaded->text);
    editor->disableTransforms(false);
    editor->SetEOLMode(eol);
    editor->ConvertEOLs(eol);
    if (keepUndo) {
        editor->EndUndoAction();
    } else {
        editor->EmptyUndoBuffer();
    }

    editor->GotoPos(std::min(caret, editor->GetLength()));
    editor->SetFirstVisibleLine(firstVisible);

    doc.markSaved();
    doc.updateModTime();
    refreshTitleFor(doc);
    editor->updateStatusBar();
    submitIntellisense(&doc, loaded->text.utf8_string());
}

void DocumentManager::promptRestartIfConfig(const std::filesystem::path& path) const {
    // Saving an in-place edit of one of FBIde's own config files (theme,
    // shortcuts, keywords, etc.) only takes effect on the next launch —
    // hot-reloading was unreliable. Offer a restart, mirroring the
    // language-change flow in GeneralPage.
    if (!m_ctx.getConfigManager().isKnownConfig(path)) {
        return;
    }
    const auto answer = wxMessageBox(
        m_ctx.tr("messages.configRestartMessage"),
        m_ctx.tr("messages.configRestartTitle"),
        wxYES_NO | wxICON_QUESTION,
        m_ctx.getUIManager().getMainFrame()
    );
    if (answer == wxYES) {
        m_ctx.getApp().scheduleRestart();
    }
}

auto DocumentManager::saveAllFiles() -> bool {
    for (auto* doc : m_ctx.getWorkspaceManager().documents()) {
        if (doc->isModified()) {
            if (!saveFile(*doc)) {
                return false;
            }
        }
    }
    return true;
}

auto DocumentManager::closeFile(Document& doc) -> bool {
    if (doc.isModified()) {
        const auto result = wxMessageBox(
            wxString::Format(m_ctx.tr("messages.fileModifiedFormat"), doc.getTitle()),
            m_ctx.tr("messages.fileModifiedTitle"),
            wxYES_NO | wxCANCEL | wxICON_EXCLAMATION,
            m_ctx.getUIManager().getMainFrame()
        );

        if (result == wxCANCEL) {
            return false;
        }
        if (result == wxYES) {
            if (!saveFile(doc)) {
                return false;
            }
        }
    }

    // Past the Cancel/Save prompt — the close is committed now. Drop the
    // intellisense graph entry + completion context here (not before the prompt,
    // so a cancelled close doesn't evict them and lose completion until re-parse).
    closeDocumentIntellisense(&doc);

    // Capture the document's session state before its editor is torn down —
    // project members only, so their scroll/cursor/folds survive to next open.
    m_ctx.getWorkspaceManager().captureDocumentSession(doc);

    // Tear down the editor/tab. A standalone document dies with its tab; a
    // persistent project member survives (editor-less) under its node.
    auto* project = doc.getProject();
    closeEditor(doc);
    if (project != nullptr && project->isEphemeral()) {
        m_ctx.getWorkspaceManager().closeStandalone(&doc); // destroys the document
    }

    // Reflect the post-close active document — PAGE_CHANGED isn't always fired
    // by AUI when the active page is removed, so push explicitly. Refresh the
    // workspace's ephemeral build context first (it drives the capabilities /
    // config the consumers below read); showSymbolsFor handles nullptr (clears);
    // onActiveDocumentChanged avoids a dangling cached pointer in the compiler
    // manager.
    m_ctx.getWorkspaceManager().onActiveDocumentChanged(getActive());
    m_ctx.getSideBarManager().showSymbolsFor(getActive());
    m_ctx.getCompilerManager().onActiveDocumentChanged(getActive());

    // Update UI state when no tabs remain.
    if (getCount() == 0) {
        auto& ui = m_ctx.getUIManager();
        ui.syncDocCommands();
        ui.syncBuildCommands();
        ui.updateTitle();
        ui.clearDocumentStatus();
    }

    return true;
}

auto DocumentManager::closeAllFiles() -> bool {
    // Snapshot the open tabs first — closeFile mutates ownership + notebook.
    for (auto* doc : openDocuments()) {
        if (!closeFile(*doc)) {
            return false;
        }
    }
    return true;
}

auto DocumentManager::closeOtherFiles(const Document& keep) -> bool {
    // Snapshot first — closeFile mutates ownership + notebook.
    for (auto* doc : openDocuments()) {
        if (doc != &keep && !closeFile(*doc)) {
            return false;
        }
    }
    return true;
}

void DocumentManager::onDocumentTypeChanged(DocumentTypeChangedEvent& event) {
    auto& doc = *event.getDocument();

    // The shared ephemeral project's capabilities follow the active document's
    // type, so a flip just needs a build-command + dropdown refresh — there is
    // no per-document project to create or tear down. Re-point the ephemeral's
    // build context first so syncBuildCommands sees the new capabilities.
    m_ctx.getWorkspaceManager().onActiveDocumentChanged(getActive());
    m_ctx.getUIManager().syncBuildCommands();
    // The configuration dropdown tracks that same project, and a type
    // flip fires no page-change event, so re-sync it explicitly.
    m_ctx.getCompilerManager().onActiveDocumentChanged(getActive());

    // The type override is project data — persist it to the `.fbp` (project
    // members only; standalone files store it in their `.fbs` session).
    m_ctx.getWorkspaceManager().persistProjectFile(doc);

    if (doc.getType() == DocumentType::FreeBASIC) {
        // Re-enter the FreeBASIC pipeline — submit the current buffer
        // for intellisense so the symbol browser populates. View-less
        // documents have no buffer; skip until a view attaches.
        if (auto* editor = doc.getEditor(); editor != nullptr) {
            submitIntellisense(&doc, editor->utf8Text());
        }
        return;
    }
    // Leaving FreeBASIC: drop any in-flight intellisense work, release
    // the symbol table (frees the shared_ptr — workers may still hold
    // a reference until they finish, which is fine), and clear the
    // sub/function browser if this is the active document.
    closeDocumentIntellisense(&doc);
    doc.setSymbols(nullptr, {});
    if (getActive() == &doc) {
        m_ctx.getSideBarManager().showSymbolsFor(nullptr);
    }
}

void DocumentManager::submitIntellisense(Document* doc, std::string content) {
    refreshIntellisenseConfig();
    intellisense().submit(doc, doc->getFilePath(), std::move(content));
}

void DocumentManager::requestCompletion(Document* doc, int pos, std::string prefix, std::size_t seq, int maxItems) {
    intellisense().requestCompletion(doc, pos, std::move(prefix), seq, maxItems);
}

void DocumentManager::rebuildKeywordCompletions() {
    // Collect candidates from the Library / Constants / Preprocessor / Custom
    // keyword groups, in config order. The worker sorts and de-duplicates them
    // when composing the completion list — here we only gather and forward.
    std::vector<wxString> keywords;
    const auto& groups = m_ctx.getConfigManager().keywords().at("groups");
    for (const auto category : { ThemeCategory::KeywordLibrary, ThemeCategory::KeywordConstants, ThemeCategory::KeywordPP, ThemeCategory::KeywordCustom }) {
        const std::string words(groups.get_or(wxString(getThemeCategoryName(category)), "").utf8_str());
        std::size_t idx = 0;
        while (idx < words.size()) {
            while (idx < words.size() && (std::isspace(static_cast<unsigned char>(words[idx])) != 0)) {
                idx++;
            }
            const std::size_t start = idx;
            while (idx < words.size() && (std::isspace(static_cast<unsigned char>(words[idx])) == 0)) {
                idx++;
            }
            if (idx > start) {
                keywords.push_back(wxString::FromUTF8(words.substr(start, idx - start)));
            }
        }
    }
    // Skip the push when the set is unchanged (e.g. a non-keyword setting changed).
    if (keywords != m_pushedKeywords) {
        m_pushedKeywords = keywords;
        intellisense().setKeywords(std::move(keywords));
    }
}

void DocumentManager::refreshIntellisenseConfig() {
    auto& compilerMgr = m_ctx.getCompilerManager();
    const auto documents = openDocuments();
    std::error_code ec;
    const auto cwd = std::filesystem::current_path(ec);

    // This runs on every submit (i.e. every edit-debounce), but the inputs only
    // change on open/close/configuration changes. Skip the re-derivation unless
    // a signature over those inputs changed: each FreeBASIC document's path and
    // its resolved compiler config (command template + fbc path), plus the cwd.
    // Capturing the resolved strings (not just the slug) also catches a Settings
    // edit that mutates a config in place without changing the pinned slug.
    std::string signature;
    for (const auto* doc : documents) {
        if (doc->getType() != DocumentType::FreeBASIC) {
            continue;
        }
        const auto& cfg = doc->getProject()->getCompilerConfig(*doc);
        signature += doc->isNew() ? std::string {} : toUtf8(doc->getFilePath());
        signature += '\n';
        signature += cfg.compileCommand.utf8_string();
        signature += '\n';
        signature += toUtf8(cfg.path);
        signature += '\n';
    }
    signature += ec ? std::string {} : toUtf8(cwd);
    if (m_intellisenseConfigSig == signature) {
        return;
    }
    m_intellisenseConfigSig = signature;

    // The worker resolves every include against one global search-dir set, but
    // the -i dirs and stock inc/ are per-document (each document's compiler
    // configuration), and a relative -i anchors to its own document's folder —
    // exactly as openInclude resolves them. Union the resolved dirs of every
    // open FreeBASIC document: over-approximating is harmless for completion (it
    // can only resolve more includes, never fewer), and keeps the worker's
    // search-dir model unchanged.
    std::vector<std::filesystem::path> dirs;
    const auto add = [&dirs](std::filesystem::path dir) {
        dir = dir.lexically_normal();
        if (!dir.empty() && std::ranges::find(dirs, dir) == dirs.end()) {
            dirs.push_back(std::move(dir));
        }
    };
    std::unordered_set<std::string> defines;
    for (const auto* doc : documents) {
        if (doc->getType() != DocumentType::FreeBASIC) {
            continue;
        }
        const auto& cfg = doc->getProject()->getCompilerConfig(*doc);
        const auto base = doc->isNew() ? std::filesystem::path {} : doc->getFilePath().parent_path();
        const auto args = CompileCommand::extractIncludesAndDefines(cfg.compileCommand);
        // -i dirs: a relative one anchors to the document's folder (fbc's working
        // dir); an unsaved document has no folder to anchor it to.
        for (auto dir : args.includePaths) {
            if (dir.is_relative()) {
                if (base.empty()) {
                    continue;
                }
                dir = base / dir;
            }
            add(std::move(dir));
        }
        // The compiler's stock inc/ (sibling of its fbc binary).
        if (!cfg.path.empty()) {
            auto fbc = cfg.path;
            if (fbc.is_relative()) {
                fbc = m_ctx.getConfigManager().getAppDir() / fbc;
            }
            add(fbc.parent_path() / "inc");
        }

        // Preprocessor defines for `#if` branch selection: the compiler's built-in
        // __FB_* presence macros (probed once per compiler, cached) plus the -d
        // command-line defines (already lowercased to match the evaluator).
        for (const auto& builtin : compilerMgr.builtinDefines(cfg.path)) {
            defines.insert(builtin);
        }
        for (auto& def : args.defines) {
            defines.insert(std::move(def));
        }
    }
    if (!ec) {
        add(cwd);
    }
    if (dirs != m_includeSearchDirs) {
        m_includeSearchDirs = dirs;
        intellisense().setIncludePaths(dirs);
    }
    if (defines != m_intellisenseDefines) {
        m_intellisenseDefines = defines;
        intellisense().setDefines(defines);
    }
}

void DocumentManager::closeDocumentIntellisense(const Document* doc) {
    intellisense().closeDocument(doc, doc->getFilePath());
}

void DocumentManager::onIntellisenseResult(wxThreadEvent& event) {
    auto result = event.GetPayload<IntellisenseResult>();
    // Validate the document is still alive — race against close.
    if (!contains(result.owner)) {
        return;
    }
    // The worker hands the owner back as const; cast away to call the setter.
    auto* doc = const_cast<Document*>(result.owner); // NOLINT(cppcoreguidelines-pro-type-const-cast)

    // A project member outlives its tab — drop a late result for a closed one.
    if (!doc->hasView()) {
        return;
    }

    // Dim the editor's inactive #if branches from this fresh parse (read the own
    // table before it is moved into the document).
    auto* editor = doc->getEditor();
    if (editor != nullptr) {
        editor->applyInactiveRanges(
            result.own ? result.own->getInactiveRanges() : std::vector<std::pair<int, int>> {}
        );
    }

    doc->setSymbols(std::move(result.own), std::move(result.imported));

    // The caret may already sit on a block keyword whose scope only this table
    // knows, or whose highlight was painted from the previous one.
    if (editor != nullptr) {
        editor->updateKeywordMatch();
    }

    // Push to the sidebar only when this document is the active one — the
    // tree always reflects the focused editor.
    if (doc == getActive()) {
        m_ctx.getSideBarManager().showSymbolsFor(doc);
    }
}

void DocumentManager::onIntellisenseCompletion(wxThreadEvent& event) {
    auto result = event.GetPayload<CompletionResult>();
    if (!contains(result.owner)) {
        return; // document closed since the request — race against close
    }
    auto* doc = const_cast<Document*>(result.owner); // NOLINT(cppcoreguidelines-pro-type-const-cast)
    if (auto* editor = doc->getEditor(); editor != nullptr) {
        editor->onCompletionResult(result.seq, result.items);
    }
}

void DocumentManager::showEditorContextMenu(Editor& editor, const wxPoint& screenPos) {
    auto* doc = findByEditor(&editor);

    // Word under the click; a keyboard-invoked menu has no position, so the
    // caret position is used instead.
    int pos = editor.GetCurrentPos();
    if (screenPos != wxDefaultPosition) {
        pos = editor.PositionFromPoint(editor.ScreenToClient(screenPos));
    }
    const wxString word = editor.GetTextRange(editor.WordStartPosition(pos, true), editor.WordEndPosition(pos, true));

    std::optional<SymbolTable::Location> def;
    std::optional<SymbolTable::Location> decl;
    if (doc != nullptr && doc->getType() == DocumentType::FreeBASIC && !word.empty()) {
        if (const auto table = doc->getSymbolTable()) {
            def = table->findDefinition(word, doc->getImportedTables());
            decl = table->findDeclaration(word, doc->getImportedTables());
        }
    }

    wxMenu menu;
    menu.Append(+CommandId::Undo, m_ctx.tr("commands.undo.name"))->Enable(editor.CanUndo());
    menu.Append(+CommandId::Redo, m_ctx.tr("commands.redo.name"))->Enable(editor.CanRedo());
    menu.AppendSeparator();
    const bool hasSelection = editor.GetSelectionStart() != editor.GetSelectionEnd();
    menu.Append(+CommandId::Cut, m_ctx.tr("commands.cut.name"))->Enable(hasSelection);
    menu.Append(+CommandId::Copy, m_ctx.tr("commands.copy.name"))->Enable(hasSelection);
    menu.Append(+CommandId::Paste, m_ctx.tr("commands.paste.name"))->Enable(editor.CanPaste());
    menu.AppendSeparator();
    menu.Append(+CommandId::SelectAll, m_ctx.tr("commands.selectAll.name"));

    if (doc != nullptr && doc->getType() == DocumentType::FreeBASIC) {
        menu.AppendSeparator();
        menu.Append(+CommandId::Reformat, m_ctx.tr("commands.reformat.name"));
    }

    if (def.has_value() || decl.has_value()) {
        menu.AppendSeparator();
        menu.Append(kGoToDefinitionId, m_ctx.tr("editorContext.goToDefinition"))->Enable(def.has_value());
        menu.Append(kGoToDeclarationId, m_ctx.tr("editorContext.goToDeclaration"))->Enable(decl.has_value());
        if (def.has_value()) {
            menu.Bind(
                wxEVT_MENU,
                [this, loc = *def](const wxCommandEvent&) { goToLocation(loc.path, loc.line); },
                kGoToDefinitionId
            );
        }
        if (decl.has_value()) {
            menu.Bind(
                wxEVT_MENU,
                [this, loc = *decl](const wxCommandEvent&) { goToLocation(loc.path, loc.line); },
                kGoToDeclarationId
            );
        }
    }
    editor.PopupMenu(&menu);
}

void DocumentManager::goToLocation(const std::filesystem::path& path, const int line) {
    Document* target = path.empty() ? getActive() : m_ctx.getWorkspaceManager().openFile(path);
    if (target != nullptr && target->getEditor() != nullptr) {
        // Symbol/Location lines are 0-based; navigateToLine expects 1-based.
        target->getEditor()->navigateToLine(line + 1);
    }
}

void DocumentManager::onIntellisenseTrackedFiles(wxThreadEvent& event) {
    if (m_watcher == nullptr) {
        return;
    }
    auto paths = event.GetPayload<std::vector<std::filesystem::path>>();
    // An include also open in a tab follows the open-document reload path; drop
    // it here so the closed-include watch never double-handles it.
    // A project member without a tab is closed as far as watching is concerned.
    std::erase_if(paths, [this](const std::filesystem::path& path) {
        const auto* doc = findByPath(path);
        return doc != nullptr && doc->hasView();
    });
    m_watcher->setIncludeWatches(std::move(paths));
}

void DocumentManager::reparseInclude(const std::filesystem::path& path) {
    intellisense().refreshFile(path);
}

void DocumentManager::syncEditCommands() {
    // Thin forwarder — `CommandManager::syncEditCommands(doc)` owns
    // the actual mask logic and the list of edit `CommandId`s. This
    // entry point exists so callers that already hold a
    // DocumentManager reference (Editor, UIManager, DocumentNotebook)
    // don't have to chain through Context for the common
    // "sync against the active doc" case.
    m_ctx.getCommandManager().syncEditCommands(getActive());
}

// ---------------------------------------------------------------------------
// Sessions
// ---------------------------------------------------------------------------

auto DocumentManager::startSession(const wxString& path) -> FileSession* {
    // Reopening the already-active session would drop the live one and re-read
    // it from disk — make it a no-op.
    if (m_session != nullptr && samePath(toFsPath(m_session->getPath()), toFsPath(path))) {
        return m_session.get();
    }
    m_session = std::make_unique<FileSession>(m_ctx, path);
    m_session->load();
    return m_session.get();
}

void DocumentManager::newSession() {
    const wxString path = promptSaveSessionPath(m_ctx, wxString(".") + SESSION_EXT);
    if (path.empty()) {
        return;
    }

    // close current session.
    m_session.reset();

    // We assume overwrite, so remove existing one.
    if (wxFileExists(path)) {
        wxRemoveFile(path);
    }

    startSession(path); // active from now; its file is written when it closes
    m_ctx.getFileHistory().addFile(toFsPath(path));
}

void DocumentManager::saveSessionAs() {
    if (m_session == nullptr) {
        return; // command is gated on an active session, but guard anyway
    }
    const wxString oldPath = m_session->getPath();
    // Pre-fill the current session's name; the dialog handles overwrite confirm.
    const wxString newPath = promptSaveSessionPath(m_ctx, m_session->getName() + "." + SESSION_EXT);
    if (newPath.empty()) {
        return; // cancelled
    }

    // Saving over the current session file is just a plain "save session".
    if (samePath(toFsPath(oldPath), toFsPath(newPath))) {
        m_session->save();
        return;
    }

    // Otherwise behave like any "Save As": the old file stays on disk. Closing
    // the live session writes it out with the latest state (its destructor saves
    // and leaves the open documents untouched); then start a fresh session at the
    // new file, adopt those same open documents into it, and snapshot it — so
    // both files now exist. activate()+save() rather than load(), which would
    // re-open whatever documents a pre-existing new file lists instead of the
    // ones currently open.
    m_session.reset();
    m_session = std::make_unique<FileSession>(m_ctx, newPath);
    m_session->activate();
    m_session->save();
    m_ctx.getFileHistory().addFile(toFsPath(newPath));
}

void DocumentManager::closeSession() {
    m_session.reset();
}

// ---------------------------------------------------------------------------
// Life cycle
// ---------------------------------------------------------------------------

auto DocumentManager::prepareToQuit() -> bool {
    if (getModifiedCount() == 0) {
        m_session.reset();
        return true;
    }

    const auto result = wxMessageBox(
        m_ctx.tr("messages.saveChanges"),
        m_ctx.tr("messages.saveBeforeExit"),
        wxYES_NO | wxCANCEL | wxICON_EXCLAMATION,
        m_ctx.getUIManager().getMainFrame()
    );

    if (result == wxCANCEL) {
        return false;
    }

    if (result == wxYES) {
        if (!saveAllFiles()) {
            return false;
        }
    }

    // Snapshot + drop the session after any save-on-exit, while all documents
    // are still open, so it records their final paths (e.g. a previously new
    // document just saved under a real name).
    m_session.reset();

    // Discard all — close every open tab without prompting (already saved, or
    // the user chose not to). Documents are owned by their projects and are
    // released at Context teardown.
    for (auto* doc : openDocuments()) {
        doc->markSaved();
        closeEditor(*doc);
    }

    auto& ui = m_ctx.getUIManager();
    ui.syncDocCommands();
    ui.syncBuildCommands();
    return true;
}

auto DocumentManager::getActive() const -> Document* {
    return m_notebook->activeDocument();
}

auto DocumentManager::getCount() const -> size_t {
    return m_notebook != nullptr ? static_cast<size_t>(m_notebook->GetPageCount()) : 0;
}

auto DocumentManager::documentsInTabOrder() const -> std::vector<Document*> {
    std::vector<Document*> result;
    if (m_notebook == nullptr) {
        return result;
    }
    const auto count = m_notebook->GetPageCount();
    result.reserve(count);
    for (size_t idx = 0; idx < count; idx++) {
        if (auto* doc = m_notebook->documentForPage(m_notebook->GetPage(idx))) {
            result.push_back(doc);
        }
    }
    return result;
}

auto DocumentManager::openDocuments() const -> std::vector<Document*> {
    std::vector<Document*> result;
    for (auto* doc : m_ctx.getWorkspaceManager().documents()) {
        if (doc->hasView()) {
            result.push_back(doc);
        }
    }
    return result;
}

// Semantically mutating (changes the active tab) even though
// notebook access goes through Unowned<>'s pointer operators.
// NOLINTNEXTLINE(readability-make-member-function-const)
void DocumentManager::setActive(Document* document) {
    if (!contains(document) || document == getActive()) {
        return;
    }
    m_notebook->selectDocument(*document);
}

auto DocumentManager::findByPath(const wxString& path) const -> Document* {
    return findByPath(toFsPath(path));
}

auto DocumentManager::findByPath(const std::filesystem::path& path) const -> Document* {
    // File identity is on-disk sameness, NOT string equality: case-insensitive
    // filesystems (macOS/Windows), symlinks, 8.3 short names, and relative paths
    // all alias the same file. std::filesystem::equivalent answers that portably
    // — `==` misses it, and weakly_canonical's case-folding is implementation-
    // defined (works under MSVC, not MinGW/libc++).
    if (path.empty()) {
        return nullptr;
    }
    std::error_code ec;
    for (auto* doc : m_ctx.getWorkspaceManager().documents()) {
        if (doc->isNew()) {
            continue;
        }
        // equivalent needs both paths to exist; a missing query matches nothing
        // (ec is set, the call returns false), which is the correct answer.
        if (std::filesystem::equivalent(doc->getFilePath(), path, ec)) {
            return doc;
        }
    }
    return nullptr;
}

auto DocumentManager::getModifiedCount() const -> size_t {
    const auto docs = m_ctx.getWorkspaceManager().documents();
    return static_cast<size_t>(std::ranges::count_if(docs, [](const Document* doc) {
        return doc->isModified();
    }));
}

auto DocumentManager::findByEditor(const wxWindow* editor) const -> Document* {
    for (auto* doc : openDocuments()) {
        if (doc->getEditor() == editor) {
            return doc;
        }
    }
    return nullptr;
}

void DocumentManager::setMinimapVisible(const bool visible) {
    for (auto* doc : openDocuments()) {
        doc->showMinimap(visible);
    }
}

auto DocumentManager::contains(const Document* doc) const -> bool {
    if (doc == nullptr) {
        return false;
    }
    const auto docs = m_ctx.getWorkspaceManager().documents();
    return std::ranges::find(docs, doc) != docs.end();
}

void DocumentManager::updateActiveTabTitle() const {
    if (const auto* doc = getActive()) {
        refreshTitleFor(*doc);
    }
}

void DocumentManager::refreshTitleFor(const Document& doc) const {
    // Tab text always reflects the doc; frame title only when the doc
    // is the focused tab. Without the active-only guard, saveAllFiles
    // walks the whole modified set and leaves the frame title pointing
    // at whichever doc was saved last rather than the visible one.
    m_notebook->updateTitle(doc);
    if (&doc == getActive()) {
        m_ctx.getUIManager().updateTitle();
    }
}

// ---------------------------------------------------------------------------
// External-file watcher integration
// ---------------------------------------------------------------------------

void DocumentManager::refreshAutoReload() {
    m_watcher->applyConfig();
    // Re-enabling the watcher dropped its include watches; ask the worker to
    // re-post its tracked set so they rebuild without waiting for an edit.
    if (m_watcher->isEnabled()) {
        intellisense().resendTrackedFiles();
    }
}

void DocumentManager::shutdownWatcher() {
    if (m_watcher != nullptr) {
        m_watcher->shutdown();
    }
}

void DocumentManager::flushExternalPending(Document& doc) {
    m_watcher->flushPending(doc);
}

void DocumentManager::refreshTabTitle(const Document& doc) const {
    m_notebook->updateTitle(doc);
}

auto DocumentManager::relocate(
    const std::filesystem::path& oldPath, const std::filesystem::path& newPath, const std::function<bool()>& rename
) -> bool {
    std::vector<Document*> affected;
    for (auto* doc : openDocuments()) {
        if (!doc->isNew() && (samePath(doc->getFilePath(), oldPath) || underPath(doc->getFilePath(), oldPath))) {
            affected.push_back(doc);
        }
    }
    // Watches are keyed by path, and on Windows a folder can't be renamed while
    // something below it is watched.
    for (auto* doc : affected) {
        m_watcher->removeDocument(*doc);
    }
    const bool renamed = rename();
    for (auto* doc : affected) {
        // The project already updated the paths of its own documents.
        if (renamed && doc->getNode() == nullptr) {
            // Keep the document at the same place below a renamed folder,
            // preserving the remainder of its path (with its original case).
            const wxString remainder = toWxString(doc->getFilePath()).Mid(normForCompare(oldPath).length());
            doc->setFilePath(toFsPath(toWxString(newPath) + remainder));
        }
        m_watcher->addDocument(*doc);
        if (renamed) {
            doc->dismissExternalNotification();
            refreshTitleFor(*doc);
        }
    }
    return renamed;
}

void DocumentManager::handleExternalDelete(const std::filesystem::path& path) {
    // Collect first — closeFile mutates the open-document set.
    std::vector<Document*> victims;
    for (auto* doc : openDocuments()) {
        if (!doc->isNew() && (samePath(doc->getFilePath(), path) || underPath(doc->getFilePath(), path))) {
            victims.push_back(doc);
        }
    }
    for (auto* doc : victims) {
        doc->setModified(false); // the file is gone; close without prompting to save
        closeFile(*doc);
    }
}

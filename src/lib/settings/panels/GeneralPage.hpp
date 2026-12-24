//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "app/Context.hpp"
#include "ui/controls/Panel.hpp"

namespace fbide {
class Context;

/// General settings tab — editor preferences, language selection.
class GeneralPage final : public Panel {
public:
    NO_COPY_AND_MOVE(GeneralPage)

    /// Construct without populating widgets; `create()` builds the UI.
    explicit GeneralPage(Context& ctx, wxWindow* parent);
    /// Build the panel widgets.
    void create() override;
    /// Commit edits back into `ConfigManager`. Always succeeds.
    void apply() override;

private:
    /// Locale lookup with empty default — sugar over `ConfigManager::locale().get_or`.
    auto tr(const wxString& path) const -> wxString {
        return getContext().getConfigManager().locale().get_or(path, "");
    }

    // Editor settings, left column: editing and saving
    bool m_syntaxHighlight;      ///< Enable syntax highlighting.
    bool m_transformKeywords;    ///< Master on/off for the per-group case transform.
    bool m_autoIndent;           ///< Auto-indent on Enter.
    bool m_codeCompletion;       ///< Symbol / keyword completion at statement start.
    bool m_braceHighlight;       ///< Highlight matching braces.
    bool m_highlightOccurrences; ///< Highlight occurrences of the identifier under the caret.
    bool m_caretLine;            ///< Highlight the line holding the caret.
    bool m_autoReload;           ///< Auto-reload documents changed outside the editor.
    wxString m_encoding;         ///< Default `TextEncoding` config key (e.g. "UTF-8").
    wxString m_eolMode;          ///< Default `EolMode` config key ("LF" / "CRLF" / "CR").

    // Editor settings, right column: display
    bool m_showLineNumbers; ///< Show line-number margin.
    bool m_foldMargin;      ///< Show fold margin.
    bool m_changeTracking;  ///< Show change-tracking (since-save) margin.
    bool m_indentGuide;     ///< Show indent guides.
    bool m_showWhiteSpaces; ///< Visualise whitespace characters.
    bool m_showLineEndings; ///< Visualise line-ending characters.
    bool m_showRightMargin; ///< Show right margin guide line.
    int m_edgeColumn;       ///< Right margin column.
    int m_tabSize;          ///< Tab width in columns.

    // FBIde settings
    wxString m_appearance;           ///< `appearance=` config value: system / dark / light (empty = platform default).
    wxString m_language;             ///< Selected locale identifier (filename stem).
    bool m_splashScreen;             ///< Show splash screen on startup.
    bool m_checkUpdatesOnLoad;       ///< Check GitHub for a newer release on startup.
    bool m_askToSaveProject;         ///< Ask before saving the files of a project for a build.
    bool m_configurationInStatusBar; ///< Compiler-config selector lives in the status bar (true) or toolbar (false).
};

} // namespace fbide

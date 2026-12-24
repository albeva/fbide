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

/// The log of the latest build or run, in a tab next to the messages: what was run, what it wrote, and how it
/// ended. `BuildReport` decides what is in it.
class CompilerLog final : public wxStyledTextCtrl {
public:
    NO_COPY_AND_MOVE(CompilerLog)

    /// How a line looks.
    enum class Style : std::uint8_t {
        Normal,
        Title,  ///< Of a build or a run.
        Detail, ///< Less important, such as a command line.
        Error,
        Warning,
        Success,
    };

    CompilerLog(wxWindow* parent, Context& ctx);

    /// Set up the looks and the event handlers. Call after construction.
    void create();

    /// Add a line, or several. An empty line goes before a title.
    void add(const wxString& text, Style style = Style::Normal);

    /// Add what a compiler wrote that ran in `directory`. A double click on a message opens the file.
    void addOutput(const wxArrayString& lines, const std::filesystem::path& directory);

    void clear();

    /// Take the font of the editor and the colours of the system.
    void updateSettings();

private:
    void onDoubleClick(wxStyledTextEvent& event);
    void onContextMenu(wxContextMenuEvent& event);
    /// Copy or Select All. The document has these otherwise.
    void onMenu(const wxCommandEvent& event);

    Context& m_ctx;
    /// Where the output of each compiler begins, and the folder that it ran in.
    std::map<int, std::filesystem::path> m_directories;
};

} // namespace fbide

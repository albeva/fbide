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
struct FbcMessage;

/// The messages of the compiler in a list, in a tab next to the `CompilerLog`.
class OutputConsole final : public wxListCtrl {
public:
    NO_COPY_AND_MOVE(OutputConsole)

    /// Construct without populating columns; `create()` does that later.
    OutputConsole(wxWindow* parent, Context& ctx);

    /// Set up columns and event handlers. Call after construction.
    void create();

    /// Add a row that shows `file` for the file of the message. Errors and warnings get an icon.
    /// Values that the message doesn't have leave their column blank.
    void addItem(const FbcMessage& message, const wxString& file);

    /// Clear all items.
    void clear();

private:
    /// List row activated — jump to the error's source location.
    void onItemActivated(wxListEvent& event);

    /// When user right clicks on the console, show the log
    void onRightClick(wxListEvent&);

    Context& m_ctx;                             ///< Application context.
    std::vector<std::filesystem::path> m_files; ///< The file of each row, as its text is made for people.

    wxDECLARE_EVENT_TABLE();
};

} // namespace fbide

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

/// Output console panel for displaying compiler messages and errors.
class OutputConsole final : public wxListCtrl {
public:
    NO_COPY_AND_MOVE(OutputConsole)

    /// Construct without populating columns; `create()` does that later.
    OutputConsole(wxWindow* parent, Context& ctx);

    /// Set up columns and event handlers. Call after construction.
    void create();

    /// Add a row. Errors and warnings get an icon. Values that the message
    /// doesn't have leave their column blank.
    void addItem(const FbcMessage& message);

    /// Clear all items.
    void clear() { DeleteAllItems(); }

private:
    /// List row activated — jump to the error's source location.
    void onItemActivated(wxListEvent& event);

    /// When user right clicks on the console, open compile log
    void onRightClick(wxListEvent&);

    Context& m_ctx; ///< Application context.

    wxDECLARE_EVENT_TABLE();
};

} // namespace fbide

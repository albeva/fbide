//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include <wx/popupwin.h>

namespace fbide {

/**
 * Small floating label that follows the mouse while an item is dragged: the
 * icon and name of the item, and where a drop would put it ("main.bas → src").
 *
 * **Owned by:** wx, as a child of the window that the drag started in. That
 * window destroys it when the drag ends.
 */
class DragLabel final : public wxPopupWindow {
public:
    NO_COPY_AND_MOVE(DragLabel)

    /// Takes over the colours and the font of `parent`.
    DragLabel(wxWindow* parent, const wxBitmap& icon, wxString name);

    /// Show `target` as the place where the item would go; empty when it can't
    /// be dropped here.
    void setTarget(const wxString& target);

    /// Show the label next to the mouse, which is at `mouse` on the screen.
    void follow(const wxPoint& mouse);

private:
    void onPaint(wxPaintEvent& event);
    /// Fit the window to the text.
    void updateSize();

    wxBitmap m_icon;
    wxString m_name;
    wxString m_text; ///< What is shown: the name, and the target if any.
};

} // namespace fbide

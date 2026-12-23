//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "DragLabel.hpp"
using namespace fbide;

namespace {
constexpr int kPadding = 6;
constexpr int kIconGap = 5;
/// Distance to the mouse, so that the pointer doesn't cover the label.
constexpr int kMouseOffset = 16;
} // namespace

DragLabel::DragLabel(wxWindow* parent, const wxBitmap& icon, wxString name)
: wxPopupWindow(parent, wxBORDER_NONE)
, m_icon(icon)
, m_name(std::move(name))
, m_text(m_name) {
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetFont(parent->GetFont());
    SetForegroundColour(parent->GetForegroundColour());
    SetBackgroundColour(parent->GetBackgroundColour());
    Bind(wxEVT_PAINT, &DragLabel::onPaint, this);
    updateSize();
}

void DragLabel::setTarget(const wxString& target) {
    static const wxString kArrow = wxString::FromUTF8("  \xE2\x86\x92  ");
    if (auto text = target.empty() ? m_name : m_name + kArrow + target; text != m_text) {
        m_text = std::move(text);
        updateSize();
        Refresh();
    }
}

void DragLabel::follow(const wxPoint& mouse) {
    SetPosition(mouse + FromDIP(wxSize(kMouseOffset, kMouseOffset)));
    if (!IsShown()) {
        Show();
    }
}

void DragLabel::updateSize() {
    const auto text = GetTextExtent(m_text);
    const auto icon = m_icon.GetLogicalSize();
    SetClientSize(
        icon.x + text.x + FromDIP(kIconGap + (2 * kPadding)),
        std::max(icon.y, text.y) + FromDIP(kPadding)
    );
}

void DragLabel::onPaint(wxPaintEvent& /*event*/) {
    wxAutoBufferedPaintDC dc(this);
    const auto size = GetClientSize();
    dc.SetPen(wxPen(wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHT)));
    dc.SetBrush(wxBrush(GetBackgroundColour()));
    dc.DrawRectangle(size);

    const auto icon = m_icon.GetLogicalSize();
    int left = FromDIP(kPadding);
    dc.DrawBitmap(m_icon, left, (size.y - icon.y) / 2, true);
    left += icon.x + FromDIP(kIconGap);
    dc.SetFont(GetFont());
    dc.SetTextForeground(GetForegroundColour());
    dc.DrawText(m_text, left, (size.y - dc.GetTextExtent(m_text).y) / 2);
}

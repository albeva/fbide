//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "Panel.hpp"
#include "app/Context.hpp"
#include "config/ConfigManager.hpp"
using namespace fbide;

Panel::Panel(Context& ctx, const wxWindowID id, wxWindow* parent)
: Layout(
      parent, id,
      wxDefaultPosition, wxDefaultSize,
      wxNO_BORDER | wxCLIP_CHILDREN | wxTAB_TRAVERSAL
  )
, m_ctx(ctx) {}

void Panel::makeTitle(const wxString& labelText) {
    text(labelText);
    separator();
}

void Panel::alignLabels(const std::vector<wxStaticText*>& labels) {
    int width = 0;
    for (const auto* label : labels) {
        if (label != nullptr) {
            width = std::max(width, label->GetBestSize().x);
        }
    }
    for (auto* label : labels) {
        if (label != nullptr) {
            label->SetMinSize(wxSize(width, -1));
        }
    }
}

void Panel::selectTab() {
    if (auto* book = dynamic_cast<wxNotebook*>(GetParent())) {
        book->SetSelection(static_cast<std::size_t>(book->FindPage(this)));
    }
}

auto Panel::iconButton(const wxArtID& art, const wxString& tooltip, const wxWindowID id) -> Unowned<wxBitmapButton> {
    const auto btn = make_unowned<wxBitmapButton>(currentParent(), id, wxArtProvider::GetBitmap(art, wxART_BUTTON));
    btn->SetToolTip(tooltip);
    add(btn);
    return btn;
}

auto Panel::text(const wxString& labelText, const LayoutItemOptions opts, const wxWindowID id, const long style) -> Unowned<wxStaticText> {
    return label(labelText, opts, id, style);
}

auto Panel::spinCtrl(int& value, const wxString& labelText, const int minVal, const int maxVal, const LayoutItemOptions opts, const wxWindowID id, const long style) -> Unowned<wxSpinCtrl> {
    if (labelText.empty()) {
        return Layout::spinCtrl(value, minVal, maxVal, opts, id, style);
    }

    Unowned<wxSpinCtrl> spin;
    hbox({ .proportion = opts.proportion,
             .expand = opts.expand,
             .alignment = SmartBoxSizer::Alignment::Center,
             .margin = false },
        [&] {
            spin = Layout::spinCtrl(value, minVal, maxVal, {}, id, style);
            const auto lbl = text(labelText, { .expand = false });
            connect(lbl, spin);
        });
    return spin;
}

auto Panel::spinCtrl(const wxString& labelText, const int minVal, const int maxVal, const LayoutItemOptions opts, const wxWindowID id, const long style) -> Unowned<wxSpinCtrl> {
    if (labelText.empty()) {
        return Layout::spinCtrl(minVal, maxVal, opts, id, style);
    }

    Unowned<wxSpinCtrl> spin;
    hbox({ .proportion = opts.proportion,
             .expand = opts.expand,
             .alignment = SmartBoxSizer::Alignment::Center,
             .margin = false },
        [&] {
            spin = Layout::spinCtrl(minVal, maxVal, {}, id, style);
            const auto lbl = text(labelText, { .expand = false });
            connect(lbl, spin);
        });
    return spin;
}

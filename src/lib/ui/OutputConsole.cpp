//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "OutputConsole.hpp"
#include "app/Context.hpp"
#include "compiler/CompilerManager.hpp"
#include "compiler/FbcOutput.hpp"
#include "utils/PathConversions.hpp"
using namespace fbide;

namespace {
/// Order of the icons given to the list.
constexpr int kNoIcon = -1;
constexpr int kErrorIcon = 0;
constexpr int kWarningIcon = 1;
} // namespace

// clang-format off
wxBEGIN_EVENT_TABLE(OutputConsole, wxListCtrl)
    EVT_LIST_ITEM_ACTIVATED(wxID_ANY,   OutputConsole::onItemActivated)
    EVT_LIST_ITEM_RIGHT_CLICK(wxID_ANY, OutputConsole::onRightClick)
    EVT_LIST_COL_RIGHT_CLICK(wxID_ANY,  OutputConsole::onRightClick)
wxEND_EVENT_TABLE()
// clang-format on

OutputConsole::OutputConsole(wxWindow* parent, Context& ctx)
: wxListCtrl(
      parent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
      wxLC_REPORT | wxLC_SINGLE_SEL | wxLC_HRULES | wxLC_VRULES
  )
, m_ctx(ctx) {}

void OutputConsole::create() {
    SetFont(wxFont(10, wxFONTFAMILY_MODERN, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL));

    wxVector<wxBitmapBundle> icons;
    icons.push_back(wxArtProvider::GetBitmapBundle(wxART_ERROR, wxART_LIST));
    icons.push_back(wxArtProvider::GetBitmapBundle(wxART_WARNING, wxART_LIST));
    SetSmallImages(icons);

    wxListItem col;
    col.SetAlign(wxLIST_FORMAT_LEFT);

    col.SetText(m_ctx.tr("panels.results.columns.line"));
    InsertColumn(0, col);
    SetColumnWidth(0, 80); // icon and line number

    col.SetText(m_ctx.tr("panels.results.columns.file"));
    InsertColumn(1, col);
    SetColumnWidth(1, 150);

    col.SetText(m_ctx.tr("panels.results.columns.errorNr"));
    InsertColumn(2, col);
    SetColumnWidth(2, 100);

    col.SetText(m_ctx.tr("panels.results.columns.message"));
    InsertColumn(3, col);
    SetColumnWidth(3, 600);
}

void OutputConsole::onItemActivated(wxListEvent& event) {
    const auto idx = event.GetIndex();
    const auto lineStr = GetItemText(idx);
    unsigned long lineNr = 0;
    if (!lineStr.empty() && lineStr.ToULong(&lineNr)) {
        wxListItem item;
        item.SetId(idx);
        item.SetColumn(1);
        item.SetMask(wxLIST_MASK_TEXT);
        GetItem(item);
        m_ctx.getCompilerManager().goToError(static_cast<int>(lineNr), item.GetText());
    }
}

void OutputConsole::onRightClick(wxListEvent& /*event*/) {
    m_ctx.getCompilerManager().showCompilerLog();
}

void OutputConsole::addItem(const FbcMessage& message) {
    wxString lineStr;
    if (message.line != -1) {
        lineStr << message.line;
    }

    const int icon = message.severity == FbcSeverity::Error   ? kErrorIcon
                   : message.severity == FbcSeverity::Warning ? kWarningIcon
                                                              : kNoIcon;
    const long idx = InsertItem(GetItemCount(), lineStr, icon);
    SetItemData(idx, 0);
    SetItem(idx, 1, toWxString(message.file));

    wxString numberStr;
    if (message.number != -1) {
        numberStr << message.number;
    }
    SetItem(idx, 2, numberStr);
    SetItem(idx, 3, message.text);
}

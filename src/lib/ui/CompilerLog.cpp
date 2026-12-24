//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "CompilerLog.hpp"
#include "app/Context.hpp"
#include "compiler/CompilerManager.hpp"
#include "compiler/FbcOutput.hpp"
#include "config/ConfigManager.hpp"
#include "config/Theme.hpp"
#include "utils/PathConversions.hpp"
using namespace fbide;

namespace {
constexpr int kFontSize = 10; // that of the list with the messages
} // namespace

CompilerLog::CompilerLog(wxWindow* parent, Context& ctx)
: wxStyledTextCtrl(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE)
, m_ctx(ctx) {}

void CompilerLog::create() {
    SetUndoCollection(false);
    SetReadOnly(true);
    SetCaretStyle(wxSTC_CARETSTYLE_INVISIBLE);
    UsePopUp(wxSTC_POPUP_NEVER);
    SetScrollWidth(1); // as wide as the longest line that was shown
    SetScrollWidthTracking(true);
    SetMarginWidth(1, 0); // the one for symbols
    SetMargins(FromDIP(4), 0);
    updateSettings();
    Bind(wxEVT_STC_DOUBLECLICK, &CompilerLog::onDoubleClick, this);
    Bind(wxEVT_CONTEXT_MENU, &CompilerLog::onContextMenu, this);
    Bind(wxEVT_MENU, [this](const wxCommandEvent& event) { onMenu(event); }, wxID_COPY);
    Bind(wxEVT_MENU, [this](const wxCommandEvent& event) { onMenu(event); }, wxID_SELECTALL);
    // On Windows the menu of the frame takes the keys also while its item is disabled.
    std::array keys { wxAcceleratorEntry(wxACCEL_CTRL, 'C', wxID_COPY), wxAcceleratorEntry(wxACCEL_CTRL, 'A', wxID_SELECTALL) };
    SetAcceleratorTable(wxAcceleratorTable(static_cast<int>(keys.size()), keys.data()));
    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& event) {
        updateSettings();
        event.Skip();
    });
}

void CompilerLog::updateSettings() {
    const auto background = wxSystemSettings::GetColour(wxSYS_COLOUR_LISTBOX);
    const auto text = wxSystemSettings::GetColour(wxSYS_COLOUR_LISTBOXTEXT);
    auto font = m_ctx.getConfigManager().getTheme().getResolvedFont(false, false, false);
    font.SetPointSize(kFontSize);
    StyleSetFont(wxSTC_STYLE_DEFAULT, font);
    StyleSetForeground(wxSTC_STYLE_DEFAULT, text);
    StyleSetBackground(wxSTC_STYLE_DEFAULT, background);
    StyleClearAll();
    const auto setColour = [this](const Style style, const wxColour& light, const wxColour& dark) {
        StyleSetForeground(static_cast<int>(style), wxSystemSettings::SelectLightDark(light, dark));
    };
    StyleSetBold(static_cast<int>(Style::Title), true);
    setColour(Style::Detail, { 110, 110, 110 }, { 150, 150, 150 });
    setColour(Style::Error, { 190, 20, 20 }, { 255, 120, 110 });
    setColour(Style::Warning, { 150, 90, 0 }, { 230, 180, 80 });
    setColour(Style::Success, { 0, 120, 40 }, { 110, 200, 120 });
    SetSelBackground(true, wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHT));
    SetSelForeground(true, wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHTTEXT));
}

void CompilerLog::add(const wxString& text, const Style style) {
    // Whoever has scrolled up or selected something wants to go on reading that.
    // The scroll bar at the bottom comes with the first long line, and takes the space of up to two.
    const bool follow = GetSelectionEmpty() && GetFirstVisibleLine() + LinesOnScreen() + 2 >= GetLineCount();
    const auto line = (style == Style::Title && GetLength() != 0 ? "\n" : "") + text + "\n";
    const auto bytes = line.utf8_string();
    const int start = GetLength();
    SetReadOnly(false);
    AppendTextRaw(bytes.c_str(), static_cast<int>(bytes.length()));
    SetReadOnly(true);
    StartStyling(start);
    SetStyling(static_cast<int>(bytes.length()), static_cast<int>(style));
    if (follow) {
        ScrollToEnd();
    }
}

void CompilerLog::addOutput(const wxArrayString& lines, const std::filesystem::path& directory) {
    if (m_directories.empty() || m_directories.rbegin()->second != directory) {
        m_directories.insert_or_assign(GetLineCount() - 1, directory);
    }
    // One call for the lines that look the same, as each has a cost.
    wxString text;
    auto style = Style::Normal;
    const auto flush = [&] {
        if (!text.empty()) {
            add(text.RemoveLast(), style);
            text.clear();
        }
    };
    for (const auto& line : lines) {
        if (line.empty()) {
            continue;
        }
        const auto severity = parseFbcLine(line, directory).severity;
        const auto next = severity == FbcSeverity::Error   ? Style::Error
                        : severity == FbcSeverity::Warning ? Style::Warning
                                                           : Style::Normal;
        if (next != style) {
            flush();
            style = next;
        }
        text += line + "\n";
    }
    flush();
}

void CompilerLog::clear() {
    SetReadOnly(false);
    ClearAll();
    SetReadOnly(true);
    SetScrollWidth(1);
    m_directories.clear();
}

void CompilerLog::onDoubleClick(wxStyledTextEvent& event) {
    const auto line = event.GetLine();
    const auto next = m_directories.upper_bound(line);
    if (next == m_directories.begin()) {
        return;
    }
    const auto message = parseFbcLine(GetLine(line).Trim(), std::prev(next)->second);
    if (message.line != -1 && wxFileExists(toWxString(message.file))) {
        m_ctx.getCompilerManager().goToError(message.line, toWxString(message.file));
    }
}

void CompilerLog::onContextMenu(wxContextMenuEvent& /*event*/) {
    wxMenu menu;
    menu.Append(wxID_COPY, m_ctx.tr("commands.copy.name"))->Enable(!GetSelectionEmpty());
    menu.Append(wxID_SELECTALL, m_ctx.tr("commands.selectAll.name"));
    PopupMenu(&menu);
}

void CompilerLog::onMenu(const wxCommandEvent& event) {
    if (event.GetId() == wxID_COPY) {
        Copy();
    } else {
        SelectAll();
    }
}

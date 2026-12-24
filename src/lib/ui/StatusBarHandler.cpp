//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "StatusBarHandler.hpp"
#include "EncodingMenu.hpp"
#include "app/Context.hpp"
#include "compiler/CompilerConfigCatalog.hpp"
#include "compiler/CompilerManager.hpp"
#include "config/ConfigManager.hpp"
#include "document/Document.hpp"
#include "document/DocumentManager.hpp"
#include "document/DocumentTypeMenu.hpp"
#include "editor/Editor.hpp"
#include "workspace/WorkspaceManager.hpp"
using namespace fbide;

namespace {
/// Field widths tuned to typical content:
///   line:col (≤ "9999 : 999"), document type (longest is "Properties"),
///   configuration or target (≈ "FBC 32bit GUI"), EOL ("CRLF"), encoding
///   ("Windows-1252"). Tighter than the legacy values — the older
///   90/100/90/140 layout left a lot of empty space on the right.
constexpr std::array kWidthsNoConfig { -1, 80, 90, 60, 110 };
constexpr std::array kWidthsWithConfig { -1, 80, 90, 130, 60, 110 };

constexpr int kProgressWidth = 160;
constexpr int kProgressRange = 1000;
constexpr int kProgressTickMs = 100;
constexpr int kTicksBeforeShown = 3;
} // namespace

void StatusBarHandler::create(wxFrame* frame) {
    m_frame = frame;
    // Build with the widest layout up-front so the click binding is
    // wired once. `applyPreference` shrinks back to 5 fields when the
    // preference is off.
    m_bar = frame->CreateStatusBar(static_cast<int>(kWidthsWithConfig.size()));
    m_bar->SetStatusWidths(static_cast<int>(kWidthsWithConfig.size()), kWidthsWithConfig.data());
    frame->SetStatusText(m_ctx.tr("common.welcome"));
    m_bar->Bind(wxEVT_LEFT_DOWN, &StatusBarHandler::onClick, this);
    m_progress = make_unowned<wxGauge>(m_bar, wxID_ANY, kProgressRange, wxDefaultPosition, wxDefaultSize, wxGA_HORIZONTAL | wxGA_SMOOTH);
    m_progress->Hide();
    m_progressTimer.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { drawProgress(); });
    m_bar->Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        placeProgress();
        event.Skip();
    });
    applyPreference();
}

void StatusBarHandler::applyPreference() {
    if (m_bar == nullptr) {
        return;
    }
    const bool prefOn = m_ctx.getConfigManager().config().get_or("commands.configurationInStatusBar", false);
    // Empty menu list = nothing to pick from, so the cell would just sit
    // empty and the click would pop a zero-item menu. Drop it from the
    // layout entirely until the user marks at least one config visible
    // again. An open project always has a target to pick.
    const bool hasEntries = !m_ctx.getCompilerManager().catalog().menuConfigs().empty()
                         || m_ctx.getWorkspaceManager().getProject() != nullptr;
    m_hasConfigField = prefOn && hasEntries;
    const std::span<const int> widths = m_hasConfigField
                                          ? std::span<const int> { kWidthsWithConfig }
                                          : std::span<const int> { kWidthsNoConfig };
    if (m_bar->GetFieldsCount() != static_cast<int>(widths.size())) {
        m_bar->SetFieldsCount(static_cast<int>(widths.size()));
    }
    m_bar->SetStatusWidths(static_cast<int>(widths.size()), widths.data());
    refreshConfigurationField();
}

void StatusBarHandler::setCursor(const int line, const int column) const {
    if (m_bar == nullptr) {
        return;
    }
    m_bar->SetStatusText(wxString::Format("%d : %d", line, column), cursorField());
}

void StatusBarHandler::setDocumentFields(const Document& doc) const {
    if (m_bar == nullptr) {
        return;
    }
    const auto typeKey = documentTypeKey(doc.getType());
    auto typeLabel = m_ctx.tr(wxString("statusbar.type.") + wxString::FromUTF8(typeKey.data(), typeKey.size()));
    if (typeLabel.empty()) {
        typeLabel = wxString::FromUTF8(typeKey.data(), typeKey.size());
    }
    m_bar->SetStatusText(typeLabel, typeField());
    m_bar->SetStatusText(wxString::FromUTF8(doc.getEolMode().toString()), eolField());
    m_bar->SetStatusText(wxString::FromUTF8(doc.getEncoding().toString()), encodingField());
    refreshConfigurationField();
}

void StatusBarHandler::clearDocumentFields() const {
    if (m_bar == nullptr) {
        return;
    }
    // Wipe every per-document cell — cursor, type, EOL and encoding. Driven
    // by the field-index helpers so both the 5- and 6-field layouts clear the
    // right cells (the 6-field layout shifts encoding to index 5, which a
    // hardcoded sweep misses). An open project still has a configuration.
    m_bar->SetStatusText("", cursorField());
    m_bar->SetStatusText("", typeField());
    m_bar->SetStatusText("", eolField());
    m_bar->SetStatusText("", encodingField());
    refreshConfigurationField();
}

void StatusBarHandler::refreshConfigurationField() const {
    if (m_bar == nullptr) {
        return;
    }
    const auto cfgField = configurationField();
    if (cfgField < 0) {
        return;
    }
    m_bar->SetStatusText(m_ctx.getCompilerManager().configurationStatusLabel(), cfgField);
}

void StatusBarHandler::startProgress() {
    if (!m_progressTimer.IsRunning()) {
        m_share.reset();
        m_progressTicks = 0;
        m_progressTimer.Start(kProgressTickMs);
    }
}

void StatusBarHandler::endProgress() {
    m_progressTimer.Stop();
    if (m_progress != nullptr) {
        m_progress->Hide();
    }
}

void StatusBarHandler::drawProgress() {
    if (++m_progressTicks < kTicksBeforeShown) {
        return;
    }
    if (!m_share) {
        m_progress->Pulse();
    } else if (const int value = static_cast<int>(*m_share * kProgressRange); value != m_progress->GetValue()) {
        m_progress->SetValue(value);
    }
    if (!m_progress->IsShown()) {
        placeProgress();
        m_progress->Show();
    }
}

void StatusBarHandler::placeProgress() const {
    wxRect rect;
    if (m_bar->GetFieldRect(0, rect)) {
        const int width = std::min(m_bar->FromDIP(kProgressWidth), rect.width / 2);
        const int margin = m_bar->FromDIP(4);
        m_progress->SetSize(rect.GetRight() - width - margin, rect.y + margin, width, rect.height - (2 * margin));
    }
}

void StatusBarHandler::onClick(wxMouseEvent& event) {
    event.Skip();
    if (m_bar == nullptr) {
        return;
    }

    // The configuration may be that of the open project, without a document.
    wxRect rect;
    if (const auto cfgField = configurationField();
        cfgField >= 0 && m_bar->GetFieldRect(cfgField, rect) && rect.Contains(event.GetPosition())) {
        const auto menu = m_ctx.getCompilerManager().buildConfigurationMenu();
        if (menu->GetMenuItemCount() == 0) {
            return; // a standalone file that can't be compiled
        }
        menu->Bind(wxEVT_MENU, [this](const wxCommandEvent& evt) {
            m_ctx.getCompilerManager().applyConfigurationMenuSelection(evt.GetId());
        });
        m_bar->PopupMenu(menu.get());
        return;
    }

    if (auto* doc = m_ctx.getDocumentManager().getActive()) {
        handleClickAt(event.GetPosition(), *doc);
    }
}

auto StatusBarHandler::handleClickAt(const wxPoint& position, Document& doc) -> bool {
    wxRect rect;

    if (m_bar->GetFieldRect(typeField(), rect) && rect.Contains(position)) {
        auto menu = DocumentTypeMenu::build(m_ctx, doc.getType());
        menu->Bind(wxEVT_MENU, [this, &doc](const wxCommandEvent& evt) {
            if (const auto type = DocumentTypeMenu::typeFromId(evt.GetId())) {
                doc.setType(*type);
                doc.getEditor()->updateStatusBar();
                m_ctx.getDocumentManager().updateActiveTabTitle();
            }
        });
        m_bar->PopupMenu(menu.get());
        return true;
    }

    if (m_bar->GetFieldRect(eolField(), rect) && rect.Contains(position)) {
        const auto menu = EncodingMenu::buildEolMenu(doc.getEolMode());
        menu->Bind(wxEVT_MENU, [&doc](const wxCommandEvent& evt) {
            if (const auto mode = EncodingMenu::eolFromId(evt.GetId())) {
                doc.setEolMode(*mode);
                doc.getEditor()->updateStatusBar();
            }
        });
        m_bar->PopupMenu(menu.get());
        return true;
    }

    if (m_bar->GetFieldRect(encodingField(), rect) && rect.Contains(position)) {
        auto menu = EncodingMenu::buildEncodingMenu(
            doc.getEncoding(),
            m_ctx.tr("statusbar.encoding.reloadWithEncoding")
        );
        menu->Bind(wxEVT_MENU, [this, &doc](const wxCommandEvent& evt) {
            if (const auto enc = EncodingMenu::encodingSaveFromId(evt.GetId())) {
                doc.setEncoding(*enc);
                m_ctx.getDocumentManager().updateActiveTabTitle();
                doc.getEditor()->updateStatusBar();
                return;
            }
            if (const auto enc = EncodingMenu::encodingReloadFromId(evt.GetId())) {
                m_ctx.getDocumentManager().reloadWithEncoding(doc, *enc);
            }
        });
        m_bar->PopupMenu(menu.get());
        return true;
    }

    return false;
}

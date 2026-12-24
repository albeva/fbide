//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "WindowBuildView.hpp"
#include "AsyncProcess.hpp"
#include "app/Context.hpp"
#include "config/ConfigManager.hpp"
#include "ui/OutputConsole.hpp"
#include "ui/UIManager.hpp"
using namespace fbide;

void WindowBuildView::clearMessages() {
    m_ctx.getUIManager().getOutputConsole().clear();
}

void WindowBuildView::clearLog() {
    m_ctx.getUIManager().getCompilerLog().clear();
}

void WindowBuildView::addMessages(const std::vector<Message>& messages) {
    // show console first, then populate it, otherwise glitches happen
    auto& ui = m_ctx.getUIManager();
    ui.showConsole();
    auto& console = ui.getOutputConsole();
    const auto thaw = FreezeLock(&console);
    for (const auto& [message, file] : messages) {
        console.addItem(message, file);
    }
}

void WindowBuildView::log(const wxString& text, const Style style) {
    m_ctx.getUIManager().getCompilerLog().add(text, style);
}

void WindowBuildView::logOutput(const wxArrayString& lines, const std::filesystem::path& directory) {
    m_ctx.getUIManager().getCompilerLog().addOutput(lines, directory);
}

void WindowBuildView::setState(const UIState state) {
    m_ctx.getUIManager().setCompilerState(state);
}

void WindowBuildView::setStatus(const wxString& text) {
    m_ctx.getUIManager().getMainFrame()->SetStatusText(text);
}

void WindowBuildView::setProgress(const double share) {
    m_ctx.getUIManager().getStatusBar().setProgress(share);
}

void WindowBuildView::showProblem(const wxString& message, const wxString& title) {
    wxMessageBox(message, title, wxICON_EXCLAMATION | wxOK, m_ctx.getUIManager().getMainFrame());
}

void WindowBuildView::onProgramEnd(const ProcessResult& result) {
    if (result.launched && m_ctx.getConfigManager().config().get_or("commands.showExitCode", false)) {
        wxString msg;
        msg << result.exitCode;
        wxMessageBox(msg, m_ctx.tr("messages.exitCode"));
    }
    auto* frame = m_ctx.getUIManager().getMainFrame();
    frame->Raise();
    frame->SetFocus();

    // ProjectBase should probably have "active" document set, which could be focused,
    // but we shouldn't try to manually guess here.
}

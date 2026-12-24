//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ConsoleBuildView.hpp"
#include "AsyncProcess.hpp"
#include "utils/ConsoleOutput.hpp"
using namespace fbide;

void ConsoleBuildView::log(const wxString& text, const Style style) {
    if (style == Style::Detail && !m_isVerbose) {
        return;
    }
    const bool isNext = std::exchange(m_hasWritten, true) && style == Style::Title;
    ConsoleOutput::writeLine((isNext ? "\n" : "") + text);
}

void ConsoleBuildView::logOutput(const wxArrayString& lines, const std::filesystem::path& /*directory*/) {
    wxString text;
    for (const auto& line : lines) {
        if (!line.empty()) {
            text += line + "\n";
        }
    }
    if (!text.empty()) {
        ConsoleOutput::write(text);
        m_hasWritten = true;
    }
}

void ConsoleBuildView::setState(const UIState state) {
    if (state == UIState::None) {
        m_onPause();
    }
}

void ConsoleBuildView::showProblem(const wxString& message, const wxString& /*title*/) {
    ConsoleOutput::writeError(message);
}

void ConsoleBuildView::onProgramEnd(const ProcessResult& result) {
    if (result.launched) {
        m_exitCode = result.exitCode;
        ConsoleOutput::ignoreOthers();
    }
}

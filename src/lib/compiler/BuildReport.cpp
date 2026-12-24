//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "BuildReport.hpp"
#include <cmake/config.hpp>
#include "CompilerManager.hpp"
#include "FbcDefines.hpp"
#include "ResourceScript.hpp"
#include "app/Context.hpp"
#include "document/Document.hpp"
#include "document/DocumentManager.hpp"
#include "editor/Editor.hpp"
#include "ui/CompilerLog.hpp"
#include "ui/OutputConsole.hpp"
#include "ui/UIManager.hpp"
#include "utils/PathConversions.hpp"
using namespace fbide;

auto fbide::describeTime(const std::chrono::steady_clock::time_point start) -> wxString {
    const std::chrono::duration<double> time = std::chrono::steady_clock::now() - start;
    return wxString::Format("%.1f s", time.count());
}

auto fbide::readMessages(const wxArrayString& lines, const std::filesystem::path& directory) -> std::vector<FbcMessage> {
    std::vector<FbcMessage> messages;
    for (std::size_t index = 0; index < lines.size(); index++) {
        const auto& line = lines[index];
        if (line.empty()) {
            continue;
        }
        if (auto found = takeResourceMessage(lines, index, directory)) {
            messages.push_back(std::move(*found));
            continue;
        }
        auto message = parseFbcLine(line, directory);
        if (message.file.empty() || !wxFileExists(toWxString(message.file))) {
            // Show the whole line, with nothing to click on.
            message = { .severity = message.severity, .text = line };
            message.text.Replace("\t", "  ");
        }
        messages.push_back(std::move(message));
    }
    return messages;
}

void BuildReport::start() {
    if (std::exchange(m_started, true)) {
        return;
    }
    auto& ui = m_ctx->getUIManager();
    ui.getOutputConsole().clear();
    ui.getCompilerLog().clear();
    m_start = std::chrono::steady_clock::now();
    m_place = currentPlace();
}

void BuildReport::addMessages(std::vector<FbcMessage> messages, const bool mayJump) {
    if (messages.empty()) {
        return;
    }
    // show console first, then populate it, otherwise glitches happen
    auto& ui = m_ctx->getUIManager();
    ui.showConsole(true);

    std::optional<FbcMessage> target;
    {
        auto& console = ui.getOutputConsole();
        const auto thaw = FreezeLock(&console);
        for (auto& message : messages) {
            m_errors += message.severity == FbcSeverity::Error ? 1 : 0;
            m_warnings += message.severity == FbcSeverity::Warning ? 1 : 0;
            console.addItem(message);
            if (!target && message.severity == FbcSeverity::Error && message.line != -1) {
                target = std::move(message);
            }
        }
    }
    // Last, as opening the file can show a dialog, and other compilers may end meanwhile.
    if (target && mayJump && !std::exchange(m_jumped, true) && currentPlace() == m_place) {
        m_ctx->getCompilerManager().goToError(target->line, toWxString(target->file));
    }
}

void BuildReport::addSystemInfo(const ResolvedCompilerConfig& config) const {
    wxString info = m_ctx->tr("dialogs.log.fbidePrefix") + wxString(cmake::project.version);
    if (const auto* system = m_ctx->getCompilerManager().findSystem(config); system != nullptr && !system->version.empty()) {
        info << "\n"
             << m_ctx->tr("dialogs.log.fbcPrefix") + system->version;
    }
    info << "\n"
         << m_ctx->tr("dialogs.log.osPrefix") + wxGetOsDescription();
    m_ctx->getUIManager().getCompilerLog().add(CompilerLogSection::SystemInfo, info);
}

auto BuildReport::summary(const wxString& title, const std::size_t compiled) const -> wxString {
    wxString counts;
    const auto add = [&](const std::size_t count, const char* one, const char* many) {
        if (count != 0) {
            auto text = m_ctx->tr(wxString("project.build.") + (count == 1 ? one : many));
            text.Replace("{count}", std::to_string(count));
            counts += (counts.empty() ? ": " : ", ") + text;
        }
    };
    add(compiled, "file", "files");
    add(m_errors, "error", "errors");
    add(m_warnings, "warning", "warnings");
    return title + counts + " (" + describeTime(m_start) + ")";
}

auto BuildReport::currentPlace() const -> Place {
    const auto* document = m_ctx->getDocumentManager().getActive();
    if (document == nullptr || document->getEditor() == nullptr) {
        return {};
    }
    return { .document = document, .caret = document->getEditor()->GetCurrentPos(), .modified = document->isModified() };
}

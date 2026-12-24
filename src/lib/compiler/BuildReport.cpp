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
#include "document/DocumentPath.hpp"
#include "editor/Editor.hpp"
#include "ui/OutputConsole.hpp"
#include "ui/UIManager.hpp"
#include "utils/PathConversions.hpp"
#include "workspace/Project.hpp"
using namespace fbide;

auto fbide::describeTime(const std::chrono::steady_clock::time_point start) -> wxString {
    const std::chrono::duration<double> time = std::chrono::steady_clock::now() - start;
    return wxString::Format("%.1f s", time.count());
}

namespace {
/// Whether gcc shows code with `line`, such as "   24 |   f( 1 );", "24015 |   f( 1 );" or "      |   ^".
auto isCodeOfGcc(const wxString& line) -> bool {
    const auto number = line.find_first_not_of("0123456789");
    return line.StartsWith(" ") || (number != wxString::npos && line.Mid(number).StartsWith(" |"));
}
} // namespace

auto fbide::readMessages(
    const wxArrayString& lines, const std::filesystem::path& directory, const std::filesystem::path& source
) -> std::vector<FbcMessage> {
    std::vector<FbcMessage> messages;
    bool isGcc = false; // the last message
    for (std::size_t index = 0; index < lines.size(); index++) {
        const auto& line = lines[index];
        if (line.empty() || (isGcc && isCodeOfGcc(line))) {
            continue;
        }
        if (auto found = takeResourceMessage(lines, index, directory)) {
            messages.push_back(std::move(*found));
            continue;
        }
        auto message = parseFbcLine(line, directory);
        isGcc = message.severity != FbcSeverity::None && message.number == -1;
        if (message.severity == FbcSeverity::Note) {
            continue;
        }
        if (message.file.empty() || !wxFileExists(toWxString(message.file))) {
            if (isGcc && message.severity == FbcSeverity::Warning) {
                continue;
            }
            if (isGcc && !source.empty()) {
                messages.push_back({ .file = source, .severity = message.severity, .text = message.text });
                continue;
            }
            // Show the whole line, with nothing to click on.
            message = { .severity = message.severity, .text = line };
            message.text.Replace("\t", "  ");
        }
        messages.push_back(std::move(message));
    }
    return messages;
}

namespace {
/// The project as the user knows it, with the target that is built.
auto describeProject(const Project& project) -> wxString {
    const auto* target = project.getTarget();
    return target != nullptr ? project.getName() + " (" + target->name + ")" : project.getName();
}
} // namespace

BuildReport::BuildReport(Context& ctx, const ProjectBase& project, const Document* source)
: m_ctx(&ctx)
, m_isStandalone(project.isEphemeral()) {
    if (!m_isStandalone) {
        const auto& opened = static_cast<const Project&>(project);
        m_folder = opened.getRoot()->path;
        m_title = describeProject(opened);
    } else if (source != nullptr) {
        m_folder = source->getFilePath().parent_path();
        m_title = source->isNew() ? ctx.tr("document.untitled") : toWxString(source->getFilePath().filename());
    }
}

auto BuildReport::shownPath(const std::filesystem::path& file) const -> wxString {
    if (file.empty() || (m_isStandalone && !underPath(file, m_folder))) {
        return toWxString(file);
    }
    return wxString::FromUTF8(toUtf8(toFsPath(makePathArgument(file, m_folder))));
}

void BuildReport::start(const wxString& file, const char* title) {
    if (std::exchange(m_started, true)) {
        return;
    }
    auto& ui = m_ctx->getUIManager();
    ui.getOutputConsole().clear();
    ui.getCompilerLog().clear();
    ui.getCompilerLog().add(m_ctx->tr(title) + ": " + (file.empty() ? m_title : file), CompilerLog::Style::Title);
    m_start = std::chrono::steady_clock::now();
    m_place = currentPlace();
}

void BuildReport::setProject(const Project& project, const std::size_t index, const std::size_t count) {
    m_project = project.getName();
    m_index = index;
    m_count = count;
    m_ctx->getUIManager().getCompilerLog().add(describeProject(project), CompilerLog::Style::Title);
    logDetail(toWxString(project.getProjectFile()));
    if (index != 0) {
        setShare(0);
    }
}

void BuildReport::addMessages(std::vector<FbcMessage> messages, const bool mayJump) {
    if (messages.empty()) {
        return;
    }
    // show console first, then populate it, otherwise glitches happen
    auto& ui = m_ctx->getUIManager();
    ui.showConsole();

    std::optional<FbcMessage> target;
    {
        auto& console = ui.getOutputConsole();
        const auto thaw = FreezeLock(&console);
        for (auto& message : messages) {
            m_errors += message.severity == FbcSeverity::Error ? 1 : 0;
            m_warnings += message.severity == FbcSeverity::Warning ? 1 : 0;
            console.addItem(message, shownPath(message.file));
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

void BuildReport::logStep(const Step& step) const {
    auto line = step.title + " (" + (step.success ? wxString {} : m_ctx->tr("panels.log.stepFailed") + ", ") + step.time + ")";
    if (!step.reason.empty()) {
        line += " - " + step.reason;
    }
    auto& log = m_ctx->getUIManager().getCompilerLog();
    log.add(line, step.success ? CompilerLog::Style::Normal : CompilerLog::Style::Error);
    log.add(step.command, CompilerLog::Style::Detail);
    log.addOutput(step.output, step.directory);
}

void BuildReport::logDetail(const wxString& text) const {
    m_ctx->getUIManager().getCompilerLog().add(text, CompilerLog::Style::Detail);
}

void BuildReport::logEnd(
    const wxString& text, const CompilerLog::Style style, const ResolvedCompilerConfig& config, const std::filesystem::path& output
) const {
    if (!output.empty()) {
        auto generated = m_ctx->tr("panels.log.generatedExecutable");
        generated.Replace("{path}", toWxString(output));
        m_ctx->getUIManager().getCompilerLog().add(generated);
    }
    auto versions = "FBIde " + wxString(cmake::project.version);
    if (const auto* system = m_ctx->getCompilerManager().findSystem(config); system != nullptr && !system->version.empty()) {
        versions += ", " + system->version;
    }
    logDetail(versions + ", " + wxGetOsDescription());
    m_ctx->getUIManager().getCompilerLog().add(text, style);
}

void BuildReport::showProgress(const wxString& text) const {
    m_ctx->getUIManager().getMainFrame()->SetStatusText(m_project.empty() ? text : m_project + ": " + text);
}

void BuildReport::setShare(const double share) const {
    m_ctx->getUIManager().getStatusBar().setProgress((static_cast<double>(m_index) + share) / static_cast<double>(m_count));
}

auto BuildReport::summary(const wxString& title, const bool withFiles) const -> wxString {
    wxString counts;
    const auto add = [&](const std::size_t count, const char* one, const char* many) {
        if (count != 0) {
            auto text = m_ctx->tr(wxString("project.build.") + (count == 1 ? one : many));
            text.Replace("{count}", std::to_string(count));
            counts += (counts.empty() ? ": " : ", ") + text;
        }
    };
    add(withFiles ? m_compiled : 0, "file", "files");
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

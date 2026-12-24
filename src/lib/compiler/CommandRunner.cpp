//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "CommandRunner.hpp"
#include "AsyncProcess.hpp"
#include "BuildReport.hpp"
#include "app/Context.hpp"
#include "ui/CompilerLog.hpp"
#include "ui/UIManager.hpp"
#include "utils/PathConversions.hpp"
using namespace fbide;

namespace {
/// The log gets slow with more characters than this. Then it only gets the last lines.
constexpr std::size_t kMaxLogged = 500'000;
constexpr std::size_t kLastLines = 50;
} // namespace

CommandRunner::~CommandRunner() {
    if (m_process != nullptr) {
        m_process->kill();
        m_process->detach();
    }
}

void CommandRunner::start(const BuildCommands& commands) {
    const bool isBefore = m_when == When::Before;
    m_command = isBefore ? commands.before : commands.after;
    m_started = std::chrono::steady_clock::now();
    auto& ui = m_ctx.getUIManager();
    ui.getCompilerLog().add(m_ctx.tr(isBefore ? "dialogs.log.sectionBefore" : "dialogs.log.sectionAfter"), m_command);
    ui.setCompilerState(UIState::Compiling);
    auto status = m_ctx.tr(isBefore ? "project.build.commands.runningBefore" : "project.build.commands.runningAfter");
    status.Replace("{command}", m_command);
    m_report.showProgress(status);

    const wxLogNull quiet; // the report says it when this fails
    auto call = makeShellCall(m_command, commands.variables);
    auto* process = AsyncProcess::execShell(
        call.commandLine, toWxString(commands.directory), std::move(call.environment),
        [this](const wxArrayString& lines) { onOutput(lines); },
        [this](const ProcessResult& result) { onEnd(result); }
    );
    if (process != nullptr) { // else this may be gone already
        m_process = process;
    }
}

void CommandRunner::stop() {
    m_stopped = true;
    if (m_process != nullptr) {
        m_process->kill();
    }
}

void CommandRunner::onOutput(const wxArrayString& lines) {
    wxString text;
    for (const auto& line : lines) {
        if (m_logged < kMaxLogged) {
            text += line + "\n";
            m_logged += line.length() + 1;
            continue;
        }
        m_last.push_back(line);
        if (m_last.size() > kLastLines) {
            m_last.pop_front();
            m_leftOut++;
        }
    }
    if (!text.empty()) {
        m_ctx.getUIManager().getCompilerLog().append(text.RemoveLast());
    }
}

void CommandRunner::onEnd(const ProcessResult& result) {
    m_process = nullptr;
    auto& log = m_ctx.getUIManager().getCompilerLog();
    if (m_leftOut != 0) {
        auto text = m_ctx.tr("dialogs.log.linesLeftOut");
        text.Replace("{count}", std::to_string(m_leftOut));
        log.append(text);
    }
    for (const auto& line : m_last) {
        log.append(line);
    }

    wxString failure;
    if (m_stopped) {
        failure = m_ctx.tr("project.build.stopped");
        log.append(failure);
    } else {
        auto text = m_ctx.tr(result.launched ? "dialogs.log.exitCodeLine" : "dialogs.log.executionFailed");
        text.Replace("{code}", std::to_string(result.exitCode));
        log.append(text + " (" + describeTime(m_started) + ")");
        if (!result) {
            const bool isBefore = m_when == When::Before;
            failure = m_ctx.tr(
                result.launched ? (isBefore ? "project.build.commands.beforeFailed" : "project.build.commands.afterFailed")
                                : (isBefore ? "project.build.commands.beforeNotStarted" : "project.build.commands.afterNotStarted")
            );
            failure.Replace("{code}", std::to_string(result.exitCode));
        }
    }
    const auto status = failure.empty() ? failure : m_report.summary(failure);
    if (!result && !m_stopped) {
        m_report.addMessages({ { .severity = FbcSeverity::Error, .text = failure + ": " + m_command } });
    }
    const auto done = std::move(m_onDone); // it may destroy this
    done(status);
}

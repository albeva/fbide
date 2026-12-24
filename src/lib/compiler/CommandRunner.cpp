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
/// How many errors of a command that failed the output list gets, or last lines when there are none.
constexpr std::size_t kMaxErrors = 100;
constexpr std::size_t kShownLines = 5;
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
    m_directory = commands.directory;
    m_started = std::chrono::steady_clock::now();
    auto& ui = m_ctx.getUIManager();
    ui.setCompilerState(UIState::Compiling);
    auto status = m_ctx.tr(isBefore ? "project.build.commands.runningBefore" : "project.build.commands.runningAfter");
    status.Replace("{command}", m_command);
    ui.getCompilerLog().add(status);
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
    wxArrayString logged;
    for (const auto& line : lines) {
        if (line.empty()) {
            continue;
        }
        if (m_errors.size() < kMaxErrors && parseFbcLine(line, m_directory).severity == FbcSeverity::Error) {
            m_errors.Add(line);
        }
        m_ending.push_back(line);
        if (m_ending.size() > kShownLines) {
            m_ending.pop_front();
        }
        if (m_logged < kMaxLogged) {
            logged.Add(line);
            m_logged += line.length() + 1;
            continue;
        }
        m_last.push_back(line);
        if (m_last.size() > kLastLines) {
            m_last.pop_front();
            m_leftOut++;
        }
    }
    m_ctx.getUIManager().getCompilerLog().addOutput(logged, m_directory);
}

void CommandRunner::showFailure(const wxString& failure) {
    auto lines = m_errors;
    if (lines.empty()) {
        for (const auto& line : m_ending) {
            lines.Add(line);
        }
    }
    auto messages = readMessages(lines, m_directory);
    messages.insert(messages.begin(), { .severity = FbcSeverity::Error, .text = failure + ": " + m_command });
    m_report.addMessages(std::move(messages));
}

void CommandRunner::onEnd(const ProcessResult& result) {
    m_process = nullptr;
    auto& log = m_ctx.getUIManager().getCompilerLog();
    if (m_leftOut != 0) {
        auto text = m_ctx.tr("panels.log.linesLeftOut");
        text.Replace("{count}", std::to_string(m_leftOut));
        log.add(text, CompilerLog::Style::Detail);
    }
    wxArrayString last;
    for (const auto& line : m_last) {
        last.Add(line);
    }
    log.addOutput(last, m_directory);

    wxString failure;
    if (m_stopped) {
        failure = m_ctx.tr("project.build.stopped");
    } else {
        auto text = m_ctx.tr(result.launched ? "panels.log.exitCodeLine" : "panels.log.executionFailed");
        text.Replace("{code}", std::to_string(result.exitCode));
        log.add(text + " (" + describeTime(m_started) + ")", result ? CompilerLog::Style::Normal : CompilerLog::Style::Error);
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
        showFailure(failure);
    }
    const auto done = std::move(m_onDone); // it may destroy this
    done(status);
}

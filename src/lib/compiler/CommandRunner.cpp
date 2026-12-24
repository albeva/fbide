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

/// Keys of the texts, by the value of `When`.
struct Texts final {
    const char* running;
    const char* failed;
    const char* notStarted;
};
constexpr std::array kTexts {
    Texts { "commands.runningBefore", "commands.beforeFailed", "commands.beforeNotStarted" },
    Texts { "make.running", "make.failed", "make.notStarted" },
    Texts { "commands.runningAfter", "commands.afterFailed", "commands.afterNotStarted" },
    Texts { "make.running", "make.failed", "make.notStarted" },
};
} // namespace

CommandRunner::~CommandRunner() {
    if (m_process != nullptr) {
        m_process->kill();
        m_process->detach();
    }
}

void CommandRunner::start(const BuildCommands& commands) {
    const std::array texts { &commands.before, &commands.build, &commands.after, &commands.clean };
    m_command = *texts.at(std::to_underlying(m_when));
    m_directory = commands.directory;
    m_started = std::chrono::steady_clock::now();
    auto& ui = m_ctx.getUIManager();
    ui.setCompilerState(UIState::Compiling);
    auto status = m_ctx.tr(wxString("project.build.") + kTexts.at(std::to_underlying(m_when)).running);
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

void CommandRunner::followMake(const wxString& line) {
    // Such as "make[1]: Entering directory 'C:/game/lib'". Some versions begin the path with a "`".
    if (const auto start = line.find(": Entering directory "); start != wxString::npos && line.length() > start + 23) {
        m_folders.push_back(toFsPath(line.Mid(start + 22, line.length() - start - 23)));
    } else if (!m_folders.empty() && line.Contains(": Leaving directory ")) {
        m_folders.pop_back();
    }
}

void CommandRunner::onOutput(const wxArrayString& lines) {
    auto& log = m_ctx.getUIManager().getCompilerLog();
    wxArrayString logged;
    for (const auto& line : lines) {
        if (line.empty()) {
            continue;
        }
        if (const auto count = m_folders.size(); isMake()) {
            const auto before = count != 0 ? m_folders.back() : m_directory;
            followMake(line);
            if (m_folders.size() != count) {
                log.addOutput(logged, before);
                logged.clear();
            }
        }
        const auto& directory = m_folders.empty() ? m_directory : m_folders.back();
        const auto severity = parseFbcLine(line, directory).severity;
        if (m_found.size() < kMaxErrors && (severity == FbcSeverity::Error || (m_when == When::Build && severity == FbcSeverity::Warning))) {
            m_found.push_back({ .text = line, .directory = directory });
        }
        m_ending.push_back({ .text = line, .directory = directory });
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
    log.addOutput(logged, m_folders.empty() ? m_directory : m_folders.back());
}

namespace {
/// The messages in `lines`.
auto readLines(const auto& lines) -> std::vector<FbcMessage> {
    std::vector<FbcMessage> messages;
    for (const auto& line : lines) {
        wxArrayString text;
        text.Add(line.text);
        std::ranges::move(readMessages(text, line.directory), std::back_inserter(messages));
    }
    return messages;
}
} // namespace

void CommandRunner::showFailure(const wxString& failure) {
    auto messages = readLines(m_found);
    if (std::ranges::none_of(messages, [](const FbcMessage& message) { return message.severity == FbcSeverity::Error; })) {
        std::ranges::move(readLines(m_ending), std::back_inserter(messages));
    }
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
            const auto& texts = kTexts.at(std::to_underlying(m_when));
            failure = m_ctx.tr(wxString("project.build.") + (result.launched ? texts.failed : texts.notStarted));
            failure.Replace("{code}", std::to_string(result.exitCode));
        }
    }
    const auto status = failure.empty() ? failure : m_report.summary(failure);
    if (!result && !m_stopped) {
        showFailure(failure);
    } else if (m_when == When::Build) {
        m_report.addMessages(readLines(m_found));
    }
    const auto done = std::move(m_onDone); // it may destroy this
    done(status);
}

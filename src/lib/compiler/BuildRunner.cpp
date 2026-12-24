//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "BuildRunner.hpp"
#include "AsyncProcess.hpp"
#include "ResourceScript.hpp"
#include "app/Context.hpp"
#include "ui/CompilerLog.hpp"
#include "ui/UIManager.hpp"
#include "utils/PathConversions.hpp"
using namespace fbide;
namespace fs = std::filesystem;

namespace {
/// How long starting compilers may take at once, and the pause after that.
constexpr auto kStartTime = std::chrono::milliseconds(20);
constexpr int kStartPauseMs = 10;
} // namespace

BuildRunner::BuildRunner(Context& ctx, Job job, std::function<void(bool)> onEnd)
: m_ctx(ctx)
, m_job(std::move(job))
, m_onEnd(std::move(onEnd)) {
    m_startTimer.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { next(); });
}

BuildRunner::~BuildRunner() {
    if (!m_running) {
        return;
    }
    killAll();
    for (const auto& active : m_active) {
        if (active.process != nullptr) {
            active.process->detach();
        }
    }
    std::ignore = m_job.record.save(m_job.recordFile, m_job.plan.directory);
}

void BuildRunner::start() {
    m_running = true;
    m_job.report.start();
    m_ctx.getUIManager().setCompilerState(UIState::Compiling);
    next();
}

void BuildRunner::stop() {
    m_stopped = true;
    m_halted = true;
    killAll();
}

void BuildRunner::killAll() {
    for (const auto& active : m_active) {
        if (active.process != nullptr) {
            active.process->kill();
        }
    }
    if (m_command != nullptr) {
        m_command->stop();
    }
}

void BuildRunner::next() {
    if (!m_running || m_command != nullptr) {
        return; // finished while a message box was shown, or all that is left is the command
    }
    const auto& plan = m_job.plan;
    const auto start = std::chrono::steady_clock::now();
    while (!m_halted && m_started < plan.compile.size() && m_active.size() < m_job.processes) {
        if (std::chrono::steady_clock::now() - start > kStartTime) {
            m_startTimer.StartOnce(kStartPauseMs);
            break;
        }
        const auto& step = plan.compile[m_started++];
        launch(&step, step.command);
    }
    if (m_active.empty() && !m_halted && !m_failed && plan.link && !std::exchange(m_linked, true)) {
        launch(nullptr, plan.link->command);
    }
    if (m_active.empty()) {
        finish();
    } else {
        showProgress();
    }
}

void BuildRunner::launch(const CompileStep* step, const wxString& command) {
    const wxLogNull quiet; // the report says it when this fails
    m_active.push_back({ .step = step, .started = std::chrono::steady_clock::now() });
    auto* process = AsyncProcess::exec(command, toWxString(m_job.plan.directory), true, [this, step](const ProcessResult& result) {
        onDone(step, result);
        if (result.launched) {
            next(); // else that is already waiting for `exec` to return
        }
    });
    if (process != nullptr) {
        m_active.back().process = process;
    }
}

void BuildRunner::onDone(const CompileStep* step, const ProcessResult& result) {
    const auto active = std::ranges::find(m_active, step, &Active::step);
    const auto time = describeTime(active->started);
    m_active.erase(active);
    if (m_stopped && !result) {
        return; // that was us
    }
    if (!result.launched) {
        m_halted = true; // the others can't be started either
    }
    if (step != nullptr) {
        onCompiled(*step, result, time);
    } else {
        onLinked(result, time);
    }
}

void BuildRunner::onCompiled(const CompileStep& step, const ProcessResult& result, const wxString& time) {
    auto& plan = m_job.plan;
    const auto includes = parseFbcIncludes(result.output, plan.directory, step.source);
    const bool success = result && finishCompile(plan, step, step.isResource ? findResourceFiles(step.source, plan.directory) : includes.files, m_job.record);
    if (success) {
        m_job.report.addCompiled();
    } else {
        m_failed = true;
    }
    log(nameOf(step.source), step.reason, step.command, includes.other, success, time);
    showMessages(readMessages(includes.other, plan.directory), result, success, step.object);
}

void BuildRunner::onLinked(const ProcessResult& result, const wxString& time) {
    const auto& plan = m_job.plan;
    const auto& link = *plan.link;
    const bool success = result && finishLink(plan, m_job.record);
    m_failed = !success;
    if (success) {
        m_job.report.addOutput();
    }
    log(nameOf(link.output), link.reason, link.command, result.output, success, time);

    std::vector<FbcMessage> messages;
    for (const auto& line : result.output) {
        if (!line.empty()) {
            messages.push_back(parseLinkerLine(line, plan.directory, link.objects));
        }
    }
#ifdef __WXMSW__
    // fbc passes all objects to the linker in one command, for which Windows has a limit of 32767
    // characters. It then says that the linker was not found.
    const bool notFound = std::ranges::any_of(result.output, [](const wxString& line) { return line.Contains("error 91:"); });
    if (constexpr std::size_t kLong = 25000; !success && link.command.length() > kLong && (notFound || !result.launched)) {
        messages = {
            { .severity = FbcSeverity::Error, .text = m_ctx.tr("project.build.tooManyFiles") },
            { .text = m_ctx.tr("project.build.tooManyFilesHint") },
        };
    }
#endif
    showMessages(std::move(messages), result, success, link.output);

    if (!success || m_job.commands.after.empty()) {
        return;
    }
    // Until the command succeeds, the output is what Clean may delete, but not up to date.
    m_job.record.output->command = 0;
    if (!m_halted) {
        m_command = std::make_unique<CommandRunner>(
            m_ctx, m_job.report, CommandRunner::When::After, [this](const wxString& failure) { onCommandDone(failure); }
        );
        m_command->start(m_job.commands);
    }
}

void BuildRunner::onCommandDone(const wxString& failure) {
    m_command.reset();
    m_commandFailure = failure;
    m_failed = !failure.empty();
    // The command may have changed the output, or deleted it. Clean has to know it also when it failed.
    const bool isThere = finishLink(m_job.plan, m_job.record);
    if (m_failed) {
        m_job.record.output->command = 0;
    } else if (!isThere) {
        m_failed = true;
        showMessages({}, { .launched = true }, false, m_job.plan.link->output);
    }
    finish();
}

void BuildRunner::showMessages(std::vector<FbcMessage> messages, const ProcessResult& result, const bool success, const fs::path& file) {
    if (!success && (messages.empty() || result)) { // no error, but no file either
        auto text = m_ctx.tr(result.launched ? "project.build.noResult" : "project.build.notStarted");
        text.Replace("{file}", nameOf(file));
        text.Replace("{code}", std::to_string(result.exitCode));
        messages.push_back({ .severity = FbcSeverity::Error, .text = text });
    }
    m_job.report.addMessages(std::move(messages));
}

void BuildRunner::log(
    const wxString& name, const BuildReason& reason, const wxString& command,
    const wxArrayString& output, const bool success, const wxString& time
) const {
    auto why = m_ctx.tr(wxString("project.build.reasons.") + reason.key);
    why.Replace("{file}", reason.file);
    auto text = m_ctx.tr("dialogs.log.reason");
    text.Replace("{reason}", why);
    text += "\n" + command;
    for (const auto& line : output) {
        if (!line.empty()) {
            text += "\n" + line;
        }
    }
    const auto outcome = success ? wxString {} : m_ctx.tr("dialogs.log.stepFailed") + ", ";
    m_ctx.getUIManager().getCompilerLog().add(name + " (" + outcome + time + ")", text);
}

void BuildRunner::finish() {
    const auto& plan = m_job.plan;
    std::ignore = m_job.record.save(m_job.recordFile, plan.directory); // else the next build does it all again
    m_running = false;

    const bool success = !m_failed && !m_halted;
    if (success && !m_job.isLast) {
        m_onEnd(true);
        return;
    }
    auto status = m_ctx.tr("project.build.upToDate");
    auto result = status;
    if (m_stopped) {
        result = m_ctx.tr("project.build.stopped");
        status = m_job.report.summary(result, true);
    } else if (!success) {
        result = m_ctx.tr("dialogs.log.failureMessage");
        status = m_commandFailure.empty() ? m_job.report.summary(m_ctx.tr("project.build.failed")) : m_commandFailure;
    } else if (!m_job.report.isUpToDate()) {
        result = m_ctx.tr("dialogs.log.successMessage");
        if (plan.link) {
            auto generated = m_ctx.tr("dialogs.log.generatedExecutable");
            generated.Replace("{path}", toWxString(plan.link->output));
            result += "\n" + generated;
        }
        status = m_job.report.summary(m_ctx.tr("project.build.done"), true);
    }
    m_ctx.getUIManager().getCompilerLog().add(CompilerLogSection::CompileResult, result);
    m_job.report.addSystemInfo(m_job.config);
    m_ctx.getUIManager().setCompilerState(UIState::None);
    m_ctx.getUIManager().getMainFrame()->SetStatusText(status);
    m_onEnd(success);
}

auto BuildRunner::nameOf(const fs::path& path) const -> wxString {
    return wxString::FromUTF8(shortName(path, m_job.plan.directory));
}

void BuildRunner::showProgress() const {
    if (m_stopped) {
        return;
    }
    // The one that runs longest is what the build waits for.
    const auto* step = m_active.front().step;
    auto text = m_ctx.tr(step != nullptr ? "project.build.compiling" : "project.build.linking");
    text.Replace("{number}", std::to_string(m_started - m_active.size() + 1));
    text.Replace("{count}", std::to_string(m_job.plan.compile.size()));
    text.Replace("{file}", nameOf(step != nullptr ? step->source : m_job.plan.link->output));
    m_job.report.showProgress(text);
}

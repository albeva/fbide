//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "BuildRunner.hpp"
#include "ResourceScript.hpp"
#include "app/Context.hpp"
#include "ui/CompilerLog.hpp"
#include "ui/UIManager.hpp"
#include "utils/BackgroundWorker.hpp"
#include "utils/PathConversions.hpp"
using namespace fbide;
namespace fs = std::filesystem;

namespace {
/// How long starting compilers may take at once, and the pause after that.
constexpr auto kStartTime = std::chrono::milliseconds(20);
constexpr int kStartPauseMs = 10;
} // namespace

BuildRunner::BuildRunner(Context& ctx, BackgroundWorker& worker, Job job, std::function<void(bool)> onEnd)
: m_ctx(ctx)
, m_worker(worker)
, m_job(std::move(job))
, m_onEnd(std::move(onEnd)) {
    m_pauseTimer.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { next(); });
}

BuildRunner::~BuildRunner() {
    killAll();
    for (const auto& active : m_active) {
        if (active.process != nullptr) {
            active.process->detach();
        }
    }
    if (m_needsSave) {
        save();
    }
}

void BuildRunner::start() {
    m_running = true;
    m_job.report.start();
    m_ctx.getUIManager().setCompilerState(UIState::Compiling);
    m_job.report.showProgress(m_ctx.tr("status.compiling"));
    m_worker.run(
        [this] {
            m_record = BuildRecord::load(m_job.recordFile, m_job.request.directory);
            m_plan = planBuild(std::move(m_job.request), m_record, m_stopped);
            m_needsSave = !m_stopped; // else it isn't complete
            return true;
        },
        [this](bool /*done*/) { next(); }
    );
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
    if (!m_pauseTimer.IsRunning()) {
        const auto start = std::chrono::steady_clock::now();
        const auto started = m_started;
        while (!m_halted && m_started < m_plan.compile.size() && m_active.size() < m_job.processes
               && std::chrono::steady_clock::now() - start < kStartTime) {
            const auto& step = m_plan.compile[m_started++];
            launch(&step, step.command);
        }
        if (m_started != started) {
            m_pauseTimer.StartOnce(kStartPauseMs); // also after one, as many compilers can end at the same time
        }
    }
    const bool isCompiled = m_halted || m_started == m_plan.compile.size();
    if (isCompiled && m_active.empty() && m_checking == 0) {
        if (m_halted || m_failed || !m_plan.link || std::exchange(m_linked, true)) {
            finish();
            return;
        }
        launch(nullptr, m_plan.link->command);
    }
    showProgress();
}

void BuildRunner::launch(const CompileStep* step, const wxString& command) {
    const wxLogNull quiet; // the report says it when this fails
    m_active.push_back({ .step = step, .started = std::chrono::steady_clock::now() });
    auto* process = AsyncProcess::exec(command, toWxString(m_plan.directory), true, [this, step](const ProcessResult& result) {
        onProcessEnd(step, result);
        if (result.launched) {
            next(); // else that is already waiting for `exec` to return
        }
    });
    if (process != nullptr) {
        m_active.back().process = process;
    }
}

void BuildRunner::onProcessEnd(const CompileStep* step, const ProcessResult& result) {
    const auto active = std::ranges::find(m_active, step, &Active::step);
    const auto time = describeTime(active->started);
    m_active.erase(active);
    if (m_stopped && !result) {
        return; // that was us
    }
    if (!result.launched) {
        m_halted = true; // the others can't be started either
    }
    m_checking++;
    m_worker.run(
        [this, step, result] { return step != nullptr ? checkCompile(*step, result) : checkLink(result); },
        [this, step, time](const Outcome& outcome) {
            m_checking--;
            onChecked(step, outcome, time);
            next();
        }
    );
}

auto BuildRunner::checkCompile(const CompileStep& step, const ProcessResult& result) -> Outcome {
    auto includes = parseFbcIncludes(result.output, m_plan.directory, step.source);
    if (step.isResource) {
        includes.files = findResourceFiles(step.source, m_plan.directory);
    }
    return {
        .result = { .exitCode = result.exitCode, .output = includes.other, .launched = result.launched },
        .success = result && finishCompile(m_plan, step, includes.files, m_record),
        .messages = readMessages(includes.other, m_plan.directory, step.source),
    };
}

auto BuildRunner::checkLink(const ProcessResult& result) -> Outcome {
    Outcome outcome { .result = result, .success = result && finishLink(m_plan, m_record) };
    if (outcome.success && !m_job.commands.after.empty()) {
        m_record.output->command = 0; // until the command succeeds, this is what Clean may delete, but not up to date
    }
    for (const auto& line : result.output) {
        if (!line.empty()) {
            outcome.messages.push_back(parseLinkerLine(line, m_plan.directory, m_plan.link->objects));
        }
    }
    return outcome;
}

void BuildRunner::onChecked(const CompileStep* step, const Outcome& outcome, const wxString& time) {
    m_done++;
    m_failed = m_failed || !outcome.success;
    const auto& command = step != nullptr ? step->command : m_plan.link->command;
    const auto& reason = step != nullptr ? step->reason : m_plan.link->reason;
    const auto& file = step != nullptr ? step->object : m_plan.link->output;

    auto title = step != nullptr ? nameOf(step->source) : m_ctx.tr("project.build.linking");
    title.Replace("{file}", nameOf(file));
    auto why = reason.key == std::string_view("compiled") ? wxString {} : m_ctx.tr(wxString("project.build.reasons.") + reason.key);
    why.Replace("{file}", reason.file);
    m_job.report.logStep({
        .title = wxString::Format("[%zu/%zu] ", m_done, countSteps()) + title,
        .reason = why,
        .command = command,
        .output = outcome.result.output,
        .directory = m_plan.directory,
        .time = time,
        .success = outcome.success,
    });

    if (step == nullptr) {
        onLinked(outcome);
        return;
    }
    if (outcome.success) {
        m_job.report.addCompiled();
    }
    showMessages(outcome, file);
}

void BuildRunner::onLinked(const Outcome& outcome) {
    const auto& link = *m_plan.link;
#ifdef __WXMSW__
    // fbc passes all objects to the linker in one command, for which Windows has a limit of 32767
    // characters. It then says that the linker was not found.
    const bool notFound = std::ranges::any_of(outcome.result.output, [](const wxString& line) { return line.Contains("error 91:"); });
    if (constexpr std::size_t kLong = 25000; !outcome.success && link.command.length() > kLong && (notFound || !outcome.result.launched)) {
        m_job.report.addMessages({
            { .severity = FbcSeverity::Error, .text = m_ctx.tr("project.build.tooManyFiles") },
            { .text = m_ctx.tr("project.build.tooManyFilesHint") },
        });
        return;
    }
#endif
    showMessages(outcome, link.output);
    if (!outcome.success) {
        return;
    }
    m_job.report.addOutput();
    if (!m_halted && !m_job.commands.after.empty()) {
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
    m_checking++;
    m_worker.run(
        [this, failed = m_failed] {
            // The command may have changed the output, or deleted it. Clean has to know it also when it failed.
            const bool isThere = finishLink(m_plan, m_record);
            if (failed) {
                m_record.output->command = 0;
            }
            return isThere;
        },
        [this](const bool isThere) {
            m_checking--;
            if (!m_failed && !isThere) {
                m_failed = true;
                showMessages({ .result = { .launched = true } }, m_plan.link->output);
            }
            next();
        }
    );
}

void BuildRunner::showMessages(const Outcome& outcome, const fs::path& file) {
    auto messages = outcome.messages;
    if (!outcome.success && (messages.empty() || outcome.result)) { // no error, but no file either
        auto text = m_ctx.tr(outcome.result.launched ? "project.build.noResult" : "project.build.notStarted");
        text.Replace("{file}", nameOf(file));
        text.Replace("{code}", std::to_string(outcome.result.exitCode));
        messages.push_back({ .severity = FbcSeverity::Error, .text = text });
    }
    m_job.report.addMessages(std::move(messages));
}

void BuildRunner::finish() {
    m_running = false;
    m_pauseTimer.Stop();
    m_worker.run(
        [this] {
            if (std::exchange(m_needsSave, false)) {
                save();
            }
            return true;
        },
        [this](bool /*done*/) { onFinished(); }
    );
}

void BuildRunner::save() const {
    std::ignore = m_record.save(m_job.recordFile, m_plan.directory); // else the next build does it all again
}

void BuildRunner::onFinished() {
    using Style = CompilerLog::Style;
    auto& report = m_job.report;
    const bool success = !m_failed && !m_halted;
    if (success && !m_job.isLast) {
        if (countSteps() == 0) {
            report.logDetail(m_ctx.tr("project.build.upToDate"));
        }
        m_onEnd(true);
        return;
    }
    wxString status;
    auto style = Style::Success;
    if (m_stopped) {
        status = report.summary(m_ctx.tr("project.build.stopped"), true);
        style = Style::Warning;
    } else if (!success) {
        status = m_commandFailure.empty() ? report.summary(m_ctx.tr("project.build.failed")) : m_commandFailure;
        style = Style::Error;
    } else if (report.isUpToDate()) {
        status = m_ctx.tr("project.build.upToDate");
    } else {
        status = report.summary(m_ctx.tr("project.build.done"), true);
    }
    if (success && report.isUpToDate()) {
        m_ctx.getUIManager().getCompilerLog().add(status, style); // no need to say with what nothing was done
    } else {
        report.logEnd(status, style, m_job.config, success && m_plan.link ? m_plan.link->output : fs::path {});
    }
    m_ctx.getUIManager().setCompilerState(UIState::None);
    m_ctx.getUIManager().getMainFrame()->SetStatusText(status);
    m_onEnd(success);
}

auto BuildRunner::nameOf(const fs::path& path) const -> wxString {
    return wxString::FromUTF8(shortName(path, m_plan.directory));
}

auto BuildRunner::countSteps() const -> std::size_t {
    return m_plan.compile.size() + (m_plan.link ? 1 : 0);
}

void BuildRunner::showProgress() const {
    if (m_stopped) {
        return;
    }
    const std::size_t commands = m_plan.link && !m_job.commands.after.empty() ? 1 : 0;
    m_job.report.setShare(static_cast<double>(m_done) / static_cast<double>(countSteps() + commands));
    if (m_active.empty()) {
        return;
    }
    // The one that runs longest is what the build waits for.
    const auto* step = m_active.front().step;
    auto text = m_ctx.tr(step != nullptr ? "project.build.compiling" : "project.build.linking");
    text.Replace("{number}", std::to_string(m_started - m_active.size() + 1));
    text.Replace("{count}", std::to_string(m_plan.compile.size()));
    text.Replace("{file}", nameOf(step != nullptr ? step->source : m_plan.link->output));
    m_job.report.showProgress(text);
}

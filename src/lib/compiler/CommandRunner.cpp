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
#include "ui/controls/Layout.hpp"
#include "utils/PathConversions.hpp"
using namespace fbide;

namespace {
/// The log gets slow with more characters than this. Then it only gets the last lines.
constexpr std::size_t kMaxLogged = 500'000;
constexpr std::size_t kLastLines = 50;

constexpr int kTextWidth = 520;
constexpr int kMinLines = 2;
constexpr int kMaxLines = 10;

/// The question before the commands of a project run for the first time. What the commands contain is
/// from someone else, so they are in fields that can be scrolled and don't interpret anything.
class CommandQuestion final : public Layout<wxDialog> {
public:
    NO_COPY_AND_MOVE(CommandQuestion)

    CommandQuestion(Context& ctx, const Project& project, const BuildCommands& commands)
    : Layout(
          ctx.getUIManager().getMainFrame(), wxID_ANY, ctx.tr("project.build.commands.title"),
          wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER
      )
    , m_ctx(ctx) {
        label(tr("question"));
        addText({}, toWxString(project.getProjectFile()), 1);
        addText("before", commands.before, kMinLines);
        addText("after", commands.after, kMinLines);
        wxString variables;
        for (const auto& [name, value] : commands.variablesFor(commands.before + "\n" + commands.after)) {
            variables += (variables.empty() ? "" : "\n") + name + " = " + showHidden(value);
        }
        if (!variables.empty()) {
            addField("variables", variables, kMinLines);
        }
        const auto note = label(tr("note"));
        note->Wrap(FromDIP(kTextWidth));

        separator();
        hbox({ .margin = false }, [&] {
            currentSizer()->AddStretchSpacer();
            button(tr("run"), {}, wxID_YES);
            m_no = button(tr("dontRun"), {}, wxID_NO);
        });
        for (const auto id : { wxID_YES, wxID_NO }) {
            Bind(wxEVT_BUTTON, [this, id](wxCommandEvent&) { EndModal(id); }, id);
        }
        // Whoever presses a key without reading must not run anything.
        m_no->SetDefault();
        m_no->SetFocus();
        SetEscapeId(wxID_NO);
        SetSizerAndFit(currentSizer());
        CentreOnParent();
    }

private:
    [[nodiscard]] auto tr(const wxString& key) const -> wxString { return m_ctx.tr("project.build.commands." + key); }

    /// A field with `text`, unless that is empty.
    void addText(const wxString& key, const wxString& text, const int minLines) {
        if (!text.empty()) {
            addField(key, showHidden(text), minLines);
        }
    }

    /// A read-only field that is as high as `shown` needs, within limits.
    void addField(const wxString& key, const wxString& shown, const int minLines) {
        if (!key.empty()) {
            label(tr(key));
        }
        const auto field = make_unowned<wxTextCtrl>(
            currentParent(), wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_MULTILINE | wxTE_READONLY | wxTE_RICH2 | wxTE_BESTWRAP
        );
        field->SetFont(wxFont(wxFontInfo(GetFont().GetPointSize()).Family(wxFONTFAMILY_TELETYPE)));
        field->ChangeValue(shown);
        int lines = 0;
        const int width = FromDIP(kTextWidth - 40); // less than there is, as lines end at a word
        for (const auto& line : wxSplit(shown, '\n', '\0')) {
            lines += 1 + (field->GetTextExtent(line).x / width);
        }
        lines = std::clamp(lines, minLines, kMaxLines);
        const int height = (lines * field->GetCharHeight()) + FromDIP(8);
        field->SetInitialSize(wxSize(FromDIP(kTextWidth), height));
        field->SetName(key.empty() ? wxString("project") : key);
        add(field, { .proportion = minLines > 1 ? height : 0 }); // who makes the dialog larger wants to see more of these
    }

    Context& m_ctx;
    Unowned<wxButton> m_no;
};
} // namespace

auto fbide::askToRunCommands(Context& ctx, const Project& project, const BuildCommands& commands) -> bool {
    CommandQuestion question(ctx, project, commands);
    return question.ShowModal() == wxID_YES;
}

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
    status.Replace("{command}", showHidden(m_command));
    ui.getMainFrame()->SetStatusText(status);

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
        m_report.addMessages({ { .severity = FbcSeverity::Error, .text = failure + ": " + showHidden(m_command) } });
    }
    const auto done = std::move(m_onDone); // it may destroy this
    done(status);
}

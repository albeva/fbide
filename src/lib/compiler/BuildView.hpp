//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "FbcOutput.hpp"
#include "ui/CompilerLog.hpp"
#include "ui/UIState.hpp"

namespace fbide {
struct ProcessResult;

/**
 * Where a build or a run shows what it does: the window of FBIde, or the console for a command like
 * `fbide build`.
 *
 * **Owned by:** `CompilerManager`.
 * **Threading:** UI thread only.
 */
class BuildView {
public:
    NO_COPY_AND_MOVE(BuildView)
    using Style = CompilerLog::Style;

    /// A message for the list, and its file as the user should see it.
    struct Message final {
        FbcMessage message;
        wxString file;
    };

    BuildView() = default;
    virtual ~BuildView() = default;

    /// Whether there is someone to ask. Without, what needs an answer has to fail with a message.
    [[nodiscard]] virtual auto isInteractive() const -> bool = 0;

    /// Forget the messages, or the log, of the last build.
    virtual void clearMessages() = 0;
    virtual void clearLog() = 0;

    /// Add to the list of messages. The log has the same as text already.
    virtual void addMessages(const std::vector<Message>& messages) = 0;

    /// Add to the log, see `CompilerLog::add` and `CompilerLog::addOutput`.
    virtual void log(const wxString& text, Style style) = 0;
    virtual void logOutput(const wxArrayString& lines, const std::filesystem::path& directory) = 0;

    /// Whether something runs now. `None` also comes between two steps.
    virtual void setState(UIState state) = 0;
    /// Show what is done now, or how it ended.
    virtual void setStatus(const wxString& text) = 0;
    /// Show how much is done, from 0 to 1.
    virtual void setProgress(double share) = 0;

    /// Tell the user why something can't be done.
    virtual void showProblem(const wxString& message, const wxString& title) = 0;

    /// The program of the user has ended, or could not be started.
    virtual void onProgramEnd(const ProcessResult& result) = 0;
};

} // namespace fbide

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "BuildView.hpp"

namespace fbide {

/**
 * Writes the log of a build to the console, for commands like `fbide build`.
 *
 * What the list of messages gets isn't written, as the log has it already.
 */
class ConsoleBuildView final : public BuildView {
public:
    NO_COPY_AND_MOVE(ConsoleBuildView)
    /// With `isVerbose` also the details, such as each call of the compiler. `onPause` is called when nothing
    /// runs any more, but the next step may follow at once.
    ConsoleBuildView(const bool isVerbose, std::function<void()> onPause)
    : m_isVerbose(isVerbose)
    , m_onPause(std::move(onPause)) {}
    ~ConsoleBuildView() override = default;

    /// The exit code of the program. Empty when none has run.
    [[nodiscard]] auto getExitCode() const -> std::optional<int> { return m_exitCode; }

    [[nodiscard]] auto isInteractive() const -> bool override { return false; }
    void clearMessages() override {}
    void clearLog() override {}
    void addMessages(const std::vector<Message>& /*messages*/) override {}
    void log(const wxString& text, Style style) override;
    void logOutput(const wxArrayString& lines, const std::filesystem::path& directory) override;
    void setState(UIState state) override;
    void setStatus(const wxString& /*text*/) override {}
    void setProgress(double /*share*/) override {}
    void showProblem(const wxString& message, const wxString& title) override;
    void onProgramEnd(const ProcessResult& result) override;

private:
    bool m_isVerbose;
    std::function<void()> m_onPause;
    bool m_hasWritten = false;
    std::optional<int> m_exitCode;
};

} // namespace fbide

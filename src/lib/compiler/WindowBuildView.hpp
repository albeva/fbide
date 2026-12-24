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
class Context;

/// Shows builds in the main frame: the output pane, the status bar and message boxes.
class WindowBuildView final : public BuildView {
public:
    NO_COPY_AND_MOVE(WindowBuildView)
    explicit WindowBuildView(Context& ctx)
    : m_ctx(ctx) {}
    ~WindowBuildView() override = default;

    [[nodiscard]] auto isInteractive() const -> bool override { return true; }
    void clearMessages() override;
    void clearLog() override;
    void addMessages(const std::vector<Message>& messages) override;
    void log(const wxString& text, Style style) override;
    void logOutput(const wxArrayString& lines, const std::filesystem::path& directory) override;
    void setState(UIState state) override;
    void setStatus(const wxString& text) override;
    void setProgress(double share) override;
    void showProblem(const wxString& message, const wxString& title) override;
    void onProgramEnd(const ProcessResult& result) override;

private:
    Context& m_ctx;
};

} // namespace fbide

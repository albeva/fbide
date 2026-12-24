//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include <chrono>
#include <deque>
#include "BuildCommands.hpp"

namespace fbide {
class AsyncProcess;
class BuildReport;
class BuildView;
class Context;
struct ProcessResult;

/**
 * Runs the command before or after the build of a project, or make to build or clean it. The log gets what it
 * writes, as it comes.
 *
 * **Owned by:** `CompilerManager` before the build and for make, else `BuildRunner` or `BuildTask`.
 * **Threading:** UI thread only, the command is asynchronous.
 */
class CommandRunner final {
public:
    NO_COPY_AND_MOVE(CommandRunner)

    enum class When : std::uint8_t {
        Before,
        Build, ///< By make. Its warnings are shown too, as it runs compilers.
        After,
        Clean, ///< By make.
    };
    /// Called once, at the end. `failure` is what to show in the status bar when the command failed or
    /// was stopped; the output list has that already. Empty when it succeeded. May destroy the runner.
    using Callback = std::function<void(const wxString& failure)>;

    CommandRunner(Context& ctx, BuildReport& report, When when, Callback onDone)
    : m_ctx(ctx)
    , m_report(report)
    , m_when(when)
    , m_onDone(std::move(onDone)) {}

    /// Ends the command without telling anyone, for when FBIde closes.
    ~CommandRunner();

    /// Run the one of `commands` that this is for.
    void start(const BuildCommands& commands);

    /// End the command and everything that it has started. It is over once that is gone.
    void stop();

private:
    void onOutput(const wxArrayString& lines);
    void onEnd(const ProcessResult& result);
    /// Show in the output list that the command failed, and why.
    void showFailure(const wxString& failure);

    /// Something that the command wrote, and the folder that a file in it is relative to.
    struct Line final {
        wxString text;
        std::filesystem::path directory;
    };
    /// Follow make to another folder, if `line` says that it goes to one or comes back.
    void followMake(const wxString& line);
    [[nodiscard]] auto view() const -> BuildView&;
    [[nodiscard]] auto isMake() const -> bool { return m_when == When::Build || m_when == When::Clean; }

    Context& m_ctx;
    BuildReport& m_report;
    When m_when;
    Callback m_onDone;
    wxString m_command;
    std::filesystem::path m_directory; ///< Where it runs.
    std::vector<std::filesystem::path> m_folders; ///< Where make is now, if not there: each was entered from the one before.
    std::chrono::steady_clock::time_point m_started {};
    AsyncProcess* m_process = nullptr; ///< Deletes itself.
    bool m_stopped = false;            ///< The user ended it.
    std::size_t m_logged = 0;          ///< Number of characters in the log.
    std::size_t m_leftOut = 0;         ///< Number of lines that were too many for it, without `m_last`.
    std::deque<wxString> m_last;       ///< The latest of these, for the end of the log.
    std::vector<Line> m_found;         ///< The first lines that are an error in a file, or a warning when it builds.
    std::deque<Line> m_ending;         ///< The last lines of all.
};

} // namespace fbide

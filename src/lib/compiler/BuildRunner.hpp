//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "BuildPlan.hpp"
#include "BuildReport.hpp"
#include "CommandRunner.hpp"

namespace fbide {
class AsyncProcess;
struct ProcessResult;

/**
 * Runs a `BuildPlan`: compiles several modules at once, and links when all of them succeeded.
 * An error in one doesn't stop the others.
 *
 * Works with the plan and the record only, so the project may be changed or closed meanwhile.
 * The record is saved however the build ends, so the next one goes on from there.
 *
 * **Owned by:** `CompilerManager`. **Threading:** UI thread only, the compilers are asynchronous.
 */
class BuildRunner final {
public:
    NO_COPY_AND_MOVE(BuildRunner)

    /// A planned build of a project.
    struct Job final {
        BuildPlan plan;
        BuildRecord record;
        std::filesystem::path recordFile;
        std::unique_ptr<wxSingleInstanceChecker> lock; ///< See `lockBuildFolder`.
        ResolvedCompilerConfig config;                 ///< For the log.
        BuildCommands commands;                        ///< The one after the build runs when something was linked.
        BuildReport report;
        std::size_t processes = 1;                     ///< How many compilers may run at once.
    };

    /// `onSuccess` is called last, when the output is up to date.
    BuildRunner(Context& ctx, Job job, std::function<void()> onSuccess);

    /// Ends the compilers without showing that, for when FBIde closes.
    ~BuildRunner();

    /// Start the build. It can end at once, when there is nothing to do.
    void start();

    /// End all compilers and start no more. The build is over once they are gone.
    void stop();

    [[nodiscard]] auto isRunning() const -> bool { return m_running; }

private:
    /// A compiler, or the linker, that runs now.
    struct Active final {
        const CompileStep* step = nullptr; ///< Null for the link.
        AsyncProcess* process = nullptr;   ///< Deletes itself.
        std::chrono::steady_clock::time_point started {};
    };

    /// Start as many compilers as possible, or the linker, or finish. Starting them takes a few ms
    /// each, so it is done bit by bit, for the UI to react in between.
    void next();
    /// Run `command` for `step`, or for the link when that is null.
    void launch(const CompileStep* step, const wxString& command);
    void killAll();

    /// A process ended, or could not be started.
    void onDone(const CompileStep* step, const ProcessResult& result);
    void onCompiled(const CompileStep& step, const ProcessResult& result, const wxString& time);
    void onLinked(const ProcessResult& result, const wxString& time);
    /// The command after the build has ended, see `CommandRunner::Callback`.
    void onCommandDone(const wxString& failure);
    void finish();

    /// Show the messages of a step. When it failed without any, say that it didn't make `file`.
    void showMessages(std::vector<FbcMessage> messages, const ProcessResult& result, bool success, const std::filesystem::path& file);
    /// Add a step to the log.
    void log(
        const wxString& name, const BuildReason& reason, const wxString& command,
        const wxArrayString& output, bool success, const wxString& time
    ) const;
    /// Show how far the build is.
    void showProgress() const;
    void setStatus(const wxString& text) const;
    /// `path` as the user knows it: relative to the project.
    [[nodiscard]] auto nameOf(const std::filesystem::path& path) const -> wxString;

    Context& m_ctx;
    Job m_job;
    std::function<void()> m_onSuccess;
    wxTimer m_startTimer;         ///< Calls `next`, to start more compilers.
    std::vector<Active> m_active; ///< Oldest first.
    std::size_t m_started = 0;    ///< Number of modules, in the order of the plan.
    std::size_t m_compiled = 0;   ///< Number of those that succeeded.
    bool m_linked = false;        ///< The link was started.
    std::unique_ptr<CommandRunner> m_command; ///< Runs after the link.
    wxString m_commandFailure;                ///< What to show in the status bar when that failed.
    bool m_running = false;
    bool m_failed = false;
    bool m_halted = false;  ///< Start nothing more.
    bool m_stopped = false; ///< The user ended it.
};

} // namespace fbide

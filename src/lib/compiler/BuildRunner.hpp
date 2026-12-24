//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "AsyncProcess.hpp"
#include "BuildPlan.hpp"
#include "BuildReport.hpp"
#include "CommandRunner.hpp"

namespace fbide {
class BackgroundWorker;

/**
 * Plans a build and runs it: compiles several modules at once, and links when all of them succeeded.
 * An error in one doesn't stop the others.
 *
 * Works with the request and the record only, so the project may be changed or closed meanwhile.
 * The record is saved however the build ends, so the next one goes on from there.
 *
 * **Owned by:** `CompilerManager`.
 * **Threading:** use it on the UI thread. The compilers are asynchronous. The worker does all that accesses
 * files: it makes the plan, looks at what each compiler has made, and has the record. The UI thread
 * only reads the steps of the plan, which don't change any more.
 */
class BuildRunner final {
public:
    NO_COPY_AND_MOVE(BuildRunner)

    /// A build of a project.
    struct Job final {
        BuildRequest request;
        std::filesystem::path recordFile;
        ResolvedCompilerConfig config; ///< For the log.
        BuildCommands commands;        ///< The one after the build runs when something was linked.
        BuildReport& report;           ///< Is there until `onEnd`.
        bool isLast = true;            ///< Else another project is built when this one succeeds, so the user isn't told of the end.
        std::size_t processes = 1;     ///< How many compilers may run at once.
    };

    /// `onEnd` is called last. It must not destroy the runner. The output is up to date with `success`.
    BuildRunner(Context& ctx, BackgroundWorker& worker, Job job, std::function<void(bool success)> onEnd);

    /// Ends the compilers without showing that, for when FBIde closes. The worker has to be gone by then.
    ~BuildRunner();

    /// Start the build.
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

    /// What a compiler or the linker has done.
    struct Outcome final {
        ProcessResult result {}; ///< Without the include tree.
        bool success = false;    ///< And the file that it should make is there.
        std::vector<FbcMessage> messages {};
    };

    /// Start as many compilers as possible, or the linker, or finish. Starting one can take many ms, so
    /// there is a pause after some of them, for the UI to react.
    void next();
    /// Run `command` for `step`, or for the link when that is null.
    void launch(const CompileStep* step, const wxString& command);
    void killAll();

    /// A process ended, or could not be started.
    void onProcessEnd(const CompileStep* step, const ProcessResult& result);
    /// On the worker: find out what it has done.
    [[nodiscard]] auto checkCompile(const CompileStep& step, const ProcessResult& result) -> Outcome;
    [[nodiscard]] auto checkLink(const ProcessResult& result) -> Outcome;
    /// Tell the user about it.
    void onChecked(const CompileStep* step, const Outcome& outcome, const wxString& time);
    void onLinked(const Outcome& outcome);
    /// The command after the build has ended, see `CommandRunner::Callback`.
    void onCommandDone(const wxString& failure);
    /// Nothing runs any more: have the record saved.
    void finish();
    void save() const;
    /// The end.
    void onFinished();

    /// Show the messages of a step. When it failed without any, say that it didn't make `file`.
    void showMessages(const Outcome& outcome, const std::filesystem::path& file);
    /// Show how far the build is.
    void showProgress() const;
    /// `path` as the user knows it: relative to the project.
    [[nodiscard]] auto nameOf(const std::filesystem::path& path) const -> wxString;
    /// How many calls of the compiler the plan has.
    [[nodiscard]] auto countSteps() const -> std::size_t;

    Context& m_ctx;
    BackgroundWorker& m_worker;
    Job m_job;
    std::function<void(bool)> m_onEnd;
    BuildPlan m_plan;                         ///< Made by the worker. Then it still changes what isn't a step.
    BuildRecord m_record;                     ///< Only for the worker.
    std::atomic_bool m_stopped = false;       ///< The user ended it.
    wxTimer m_pauseTimer;                     ///< Calls `next` after a pause.
    std::vector<Active> m_active;             ///< Oldest first.
    std::size_t m_started = 0;                ///< Number of modules, in the order of the plan.
    std::size_t m_checking = 0;               ///< Number of steps that the worker has.
    std::size_t m_done = 0;                   ///< Number of steps that were shown.
    bool m_linked = false;                    ///< The link was started.
    std::unique_ptr<CommandRunner> m_command; ///< Runs after the link.
    wxString m_commandFailure;                ///< What to show in the status bar when that failed.
    bool m_running = false;
    bool m_needsSave = false; ///< Whether `m_record` has news. Set and cleared by the worker.
    bool m_failed = false;
    bool m_halted = false; ///< Start nothing more.
};

} // namespace fbide

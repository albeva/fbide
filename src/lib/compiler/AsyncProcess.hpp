//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include <wx/timer.h>

namespace fbide {

/// Result of an async process execution.
struct ProcessResult final {
    int exitCode = -1;    ///< Process exit code (`-1` when launch failed).
    wxArrayString output; ///< Captured lines (when redirected): stdout, then stderr.

    /// True if the process was launched successfully and terminated.
    /// False if wxExecute failed to start the process.
    bool launched = false;

    /// Convenience: true if launched and exited with code 0.
    [[nodiscard]] explicit operator bool() const { return launched && exitCode == EXIT_SUCCESS; }
};

/// Reusable async process wrapper.
///
/// Launches a command asynchronously, optionally captures stdout/stderr,
/// and invokes a callback with the result. Always calls the callback
/// exactly once, even if the process fails to launch.
///
/// The output is read while the process runs, as a pipe holds only a few KB and
/// a process that writes more waits until there is room. That is polled: wx gives
/// no notice of new data, and a thread that blocks on the pipe would hang for as
/// long as any descendant of the process keeps it open.
///
/// Self-managing lifetime — caller must allocate with new,
/// the process deletes itself after invoking the callback.
class AsyncProcess final : wxProcess {
public:
    NO_COPY_AND_MOVE(AsyncProcess)

    /// Termination callback signature.
    using Callback = std::function<void(ProcessResult)>;

    /// Launch the command asynchronously.
    /// @param command    The command line to execute.
    /// @param workingDir Working directory for the process. Empty = inherit.
    /// @param redirect   If true, capture stdout/stderr into ProcessResult::output. That is a compiler
    ///                   and no program of the user, so it has a lower priority on Windows.
    /// @param callback Called exactly once when the process terminates (or fails to launch).
    /// @return The running process, or nullptr if it failed to launch (in
    ///         which case the callback has already fired and the object is
    ///         gone — nothing to store).
    static auto exec(
        const wxString& command,
        const wxString& workingDir,
        bool redirect,
        Callback&& callback
    ) -> AsyncProcess*;

    /// End the process and all processes that it has started, without waiting for that.
    void kill();

    /// Sever the termination callback. Call this when the callback's owner
    /// is about to be destroyed while the process may still be running, so a
    /// late OnTerminate can't dereference freed memory. The object still
    /// self-deletes when the process eventually terminates.
    void detach();

private:
    /// Create an async process.
    /// @param callback Called exactly once when the process terminates (or fails to launch).
    explicit AsyncProcess(Callback&& callback);

    /// Launch the command asynchronously.
    /// @param command    The command line to execute.
    /// @param workingDir Working directory for the process. Empty = inherit.
    /// @param redirect   If true, capture stdout/stderr into ProcessResult::output.
    /// @return true if launched; false if launch failed (in which case the
    ///         callback has fired and the object has deleted itself).
    auto exec(
        const wxString& command,
        const wxString& workingDir,
        bool redirect
    ) -> bool;

    /// wxProcess hook — invoked when the child process exits. Calls `m_callback`
    /// then deletes `this`.
    // ReSharper disable once CppOverrideWithDifferentVisibility
    void OnTerminate(int pid, int status) override;

    /// Append a block of what is in the pipe now to `m_stdout` and `m_stderr`,
    /// without waiting for more. Returns false when both are empty.
    auto readPipes() -> bool;

    /// Decode `bytes` and append the lines to `output`.
    static void addLines(const std::string& bytes, wxArrayString& output);

    Callback m_callback;  ///< User-supplied termination callback.
    wxTimer m_readTimer;  ///< Calls `readPipes` while the process runs.
    std::string m_stdout; ///< What it wrote so far. Raw, as a block may end inside a character.
    std::string m_stderr; ///< The same for the error stream.
#ifdef __WXMSW__
    std::shared_ptr<void> m_job; ///< Job object with the process and all that it starts.
#endif
};

} // namespace fbide

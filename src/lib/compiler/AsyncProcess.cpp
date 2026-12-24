//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "AsyncProcess.hpp"
#include <wx/mstream.h>
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif
using namespace fbide;

namespace {
/// Time between two looks at the pipes. When a pipe is full the process waits for
/// the next one, so this is as short as timers on Windows get.
constexpr int kReadIntervalMs = 10;

#ifdef __WXMSW__
/// Below normal. Many compilers can run at the same time, and the UI has to react meanwhile.
/// Elsewhere wxWidgets makes a higher priority of this, which only root may have.
constexpr unsigned kCompilerPriority = 40;
#endif

/// The most that is read at once, so that a process which never stops writing
/// can't block the UI.
constexpr std::size_t kReadBlock = 65536;

auto readBlock(wxInputStream* stream, std::string& bytes) -> bool {
    if (stream == nullptr || !stream->CanRead()) {
        return false;
    }
    const auto size = bytes.size();
    bytes.resize(size + kReadBlock);
    stream->Read(bytes.data() + size, kReadBlock); // returns what there is
    bytes.resize(size + stream->LastRead());
    return bytes.size() > size;
}

#ifdef __WXMSW__
/// Put the process `pid` into a job object. Children that it starts from now on are in it, too.
/// Null when that isn't possible: before Windows 8, FBIde must not be in a job itself.
auto makeJob(const long pid) -> std::shared_ptr<void> {
    std::shared_ptr<void> job(::CreateJobObject(nullptr, nullptr), [](void* handle) {
        if (handle != nullptr) {
            ::CloseHandle(handle);
        }
    });
    auto* process = ::OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, static_cast<DWORD>(pid));
    const bool assigned = job != nullptr && process != nullptr && ::AssignProcessToJobObject(job.get(), process) != FALSE;
    if (process != nullptr) {
        ::CloseHandle(process);
    }
    return assigned ? job : nullptr;
}
#endif
} // namespace

auto AsyncProcess::exec(const wxString& command, const wxString& workingDir, const bool redirect, Callback&& callback) -> AsyncProcess* {
    auto* self = new AsyncProcess(std::move(callback));
    if (!self->exec(command, workingDir, redirect)) {
        // Launch failed: `self` already invoked the callback and deleted
        // itself. Hand back nullptr so the caller's pointer stays honest.
        return nullptr;
    }
    return self;
}

AsyncProcess::AsyncProcess(Callback&& callback)
: wxProcess(nullptr)
, m_callback(std::move(callback))
, m_readTimer(this) {
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { readPipes(); });
}

auto AsyncProcess::exec(
    const wxString& command,
    const wxString& workingDir,
    const bool redirect
) -> bool {
    if (redirect) {
        Redirect();
#ifdef __WXMSW__
        SetPriority(kCompilerPriority);
#endif
    }

    wxExecuteEnv env;
    env.cwd = workingDir;
    const long pid = wxExecute(command, wxEXEC_ASYNC | wxEXEC_MAKE_GROUP_LEADER, this, &env);

    if (pid == 0) {
        m_callback(ProcessResult {});
        delete this; // NOLINT(*-owning-memory)
        return false;
    }
    if (redirect) {
        m_readTimer.Start(kReadIntervalMs);
#ifdef __WXMSW__
        // The process runs already, but takes longer to start another one than we take for this.
        m_job = makeJob(pid);
#endif
    }
    return true;
}

void AsyncProcess::detach() {
    // Sever the termination callback. The callback captures its owner by
    // reference; once that owner is gone, a still-pending OnTerminate must
    // not touch it. The object still self-deletes on termination as usual.
    m_callback = nullptr;
}

void AsyncProcess::kill() {
    const auto pid = static_cast<int>(GetPid());
    if (pid == 0) {
        return;
    }
#ifdef __WXMSW__
    // wxWidgets looks for the children in a list of all processes. That blocks for some ms per
    // process, and misses those that are started meanwhile.
    if (m_job != nullptr && ::TerminateJobObject(m_job.get(), static_cast<UINT>(-1)) != FALSE) {
        return;
    }
#endif
    // Elsewhere the process is the leader of a group with all its children.
    const auto err = wxProcess::Kill(pid, wxSIGKILL, wxKILL_CHILDREN);
    if (err != wxKILL_OK) {
        wxLogError("Failed to kill process %ld: error %d", pid, static_cast<int>(err));
    }
}

void AsyncProcess::OnTerminate(int /*pid*/, const int status) {
    ProcessResult result;
    result.exitCode = status;
    result.launched = true;

    m_readTimer.Stop(); // the callback may run an event loop
    while (readPipes()) {
    }
    addLines(m_stdout, result.output);
    addLines(m_stderr, result.output);

    if (m_callback) {
        m_callback(std::move(result));
    }
    delete this; // NOLINT(*-owning-memory)
}

auto AsyncProcess::readPipes() -> bool {
    const bool out = readBlock(GetInputStream(), m_stdout);
    const bool err = readBlock(GetErrorStream(), m_stderr);
    return out || err;
}

void AsyncProcess::addLines(const std::string& bytes, wxArrayString& output) {
    wxMemoryInputStream stream(bytes.data(), bytes.size());
    // UTF-8, or else the code page of the system, which fbc uses on Windows.
    wxTextInputStream text(stream, " \t", wxConvAuto(wxFONTENCODING_SYSTEM));
    while (!stream.Eof()) {
        auto line = text.ReadLine();
        if (!line.Strip(wxString::both).empty() || !stream.Eof()) {
            output.Add(std::move(line));
        }
    }
}

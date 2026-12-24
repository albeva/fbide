//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "AsyncProcess.hpp"
#include <wx/mstream.h>
using namespace fbide;

namespace {
/// Time between two looks at the pipes. When a pipe is full the process waits for
/// the next one, so this is as short as timers on Windows get.
constexpr int kReadIntervalMs = 10;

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
    wxTextInputStream text(stream);
    while (!stream.Eof()) {
        auto line = text.ReadLine();
        if (!line.Strip(wxString::both).empty() || !stream.Eof()) {
            output.Add(std::move(line));
        }
    }
}

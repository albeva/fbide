//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "AsyncProcess.hpp"
#include <chrono>
#include <thread>
#include <wx/mstream.h>
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif
using namespace fbide;

namespace {
/// Time between two looks at the pipes. When a pipe is full the process waits for
/// the next one, so this is as short as timers on Windows get.
constexpr int kReadIntervalMs = 10;

/// How long to go on reading from a process that writes much, as a pipe only holds some KB.
constexpr auto kReadTime = std::chrono::milliseconds(5);

#ifdef __WXMSW__
/// Below normal. Many compilers can run at the same time, and the UI has to react meanwhile.
/// Elsewhere wxWidgets makes a higher priority of this, which only root may have.
constexpr unsigned kCompilerPriority = 40;
#endif

/// The most that is read at once, so that a process which never stops writing
/// can't block the UI.
constexpr std::size_t kReadBlock = 65536;

/// How often to read what is still in the pipes after a process has ended. They hold less than one block.
constexpr int kLastBlocks = 100;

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

/// Where to cut `bytes`, a part of a line, so that a character of UTF-8 stays whole: before the last one.
auto findCharacterEnd(const std::string_view bytes) -> std::size_t {
    const auto last = std::ranges::find_if(bytes.rbegin(), bytes.rend(), [](const char ch) {
        return (static_cast<unsigned char>(ch) & 0xC0U) != 0x80U;
    });
    const auto end = static_cast<std::size_t>(bytes.rend() - last);
    return end > 1 ? end - 1 : bytes.size();
}

/// Decode a line of a shell or of a program that it runs. Each has its own idea of the encoding, so
/// look at every line.
auto decodeLine(std::string bytes) -> wxString {
    std::erase(bytes, '\0'); // such as from UTF-16, which can be read without them
    if (auto text = wxString::FromUTF8(bytes); !text.empty() || bytes.empty()) {
        return text;
    }
#ifdef __WXMSW__
    // The commands of cmd itself and many programs use the code page of the console, which isn't the
    // one of Windows. Others use that, such as fbc, but nothing in the bytes tells.
    const auto size = static_cast<int>(bytes.size());
    std::wstring wide(bytes.size(), L'\0'); // never has more characters than bytes
    wide.resize(static_cast<std::size_t>(::MultiByteToWideChar(CP_OEMCP, 0, bytes.data(), size, wide.data(), size)));
    return wxString(wide);
#else
    return wxString::From8BitData(bytes.data(), bytes.size());
#endif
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

auto AsyncProcess::exec(
    const wxString& command, const wxString& workingDir, const bool redirect, Callback&& callback, wxEnvVariableHashMap variables
) -> AsyncProcess* {
    auto* self = new AsyncProcess(std::move(callback));
    if (!self->exec(command, wxExecuteEnv { .cwd = workingDir, .env = std::move(variables) }, redirect)) {
        // Launch failed: `self` already invoked the callback and deleted
        // itself. Hand back nullptr so the caller's pointer stays honest.
        return nullptr;
    }
    return self;
}

auto AsyncProcess::execShell(
    const wxString& command, const wxString& workingDir, wxEnvVariableHashMap variables, OutputCallback&& onOutput, Callback&& callback
) -> AsyncProcess* {
    auto* self = new AsyncProcess(std::move(callback));
    self->m_onOutput = std::move(onOutput);
    if (!self->exec(command, wxExecuteEnv { .cwd = workingDir, .env = std::move(variables) }, true)) {
        return nullptr;
    }
    self->CloseOutput(); // its input
    return self;
}

auto AsyncProcess::execInConsole(
    const wxString& command, const wxString& workingDir, wxEnvVariableHashMap variables, Callback&& callback
) -> AsyncProcess* {
    auto* self = new AsyncProcess(std::move(callback));
    // Not in a group of its own: that would keep Ctrl+C from it, and on Unix the terminal too.
    if (!self->exec(command, wxExecuteEnv { .cwd = workingDir, .env = std::move(variables) }, false, wxEXEC_ASYNC)) {
        return nullptr;
    }
    return self;
}

AsyncProcess::AsyncProcess(Callback&& callback)
: wxProcess(nullptr)
, m_callback(std::move(callback))
, m_readTimer(this) {
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        const auto end = std::chrono::steady_clock::now() + kReadTime;
        while (readPipes() && std::chrono::steady_clock::now() < end) {
            std::this_thread::yield();
        }
    });
}

auto AsyncProcess::exec(
    const wxString& command,
    const wxExecuteEnv& env,
    const bool redirect,
    const int flags
) -> bool {
    if (redirect) {
        Redirect();
#ifdef __WXMSW__
        SetPriority(kCompilerPriority);
#endif
    }

    const long pid = wxExecute(command, flags, this, &env);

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
    // Sever the callbacks. They capture their owner by
    // reference; once that owner is gone, a still-pending OnTerminate must
    // not touch it. The object still self-deletes on termination as usual.
    m_callback = nullptr;
    m_onOutput = nullptr;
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
    // Not without end, as something that the process has started may still write.
    for (int blocks = 0; blocks < kLastBlocks && readPipes(); blocks++) {
    }
    if (m_onOutput) {
        m_stdout += m_stderr; // only has something when the shell itself has failed
        handOver(true);
    } else {
        addLines(m_stdout, result.output);
        addLines(m_stderr, result.output);
    }

    if (m_callback) {
        m_callback(std::move(result));
    }
    delete this; // NOLINT(*-owning-memory)
}

auto AsyncProcess::readPipes() -> bool {
    const bool out = readBlock(GetInputStream(), m_stdout);
    const bool err = readBlock(GetErrorStream(), m_stderr);
    if (out && m_onOutput) {
        handOver(false);
    }
    return out || err;
}

void AsyncProcess::handOver(const bool all) {
    wxArrayString lines;
    std::string_view rest { m_stdout };
    while (!rest.empty()) {
        auto end = rest.find_first_of("\r\n");
        const bool complete = end != std::string_view::npos && (rest[end] == '\n' || end + 1 < rest.size());
        if (!complete && !all && rest.size() < kReadBlock) {
            break; // the rest of the line will come, or a "\n" after the "\r"
        }
        const bool isCut = end == std::string_view::npos;
        if (isCut) {
            end = all ? rest.size() : findCharacterEnd(rest);
        }
        lines.Add(decodeLine(std::string(rest.substr(0, end))));
        rest.remove_prefix(end);
        if (!isCut) {
            rest.remove_prefix(rest.starts_with("\r\n") ? 2 : 1);
        }
    }
    m_stdout.erase(0, m_stdout.size() - rest.size());
    if (!lines.empty()) {
        m_onOutput(lines);
    }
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

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/library/Process.hpp"
#ifdef _WIN32
#include <windows.h>
#include "script/Paths.hpp"
using namespace fbide::script;

namespace {

struct CloseHandleOf {
    void operator()(void* handle) const {
        if (handle != INVALID_HANDLE_VALUE) {
            CloseHandle(handle);
        }
    }
};
using Handle = std::unique_ptr<void, CloseHandleOf>;

/// A system call that failed. Never leaves this file.
struct Failure {
    DWORD code = GetLastError();
};

void require(const BOOL isDone) {
    if (isDone == FALSE) {
        throw Failure {};
    }
}

auto toWide(const std::string_view text) -> std::wstring {
    return toPath(text).wstring();
}

/// Let started programs use a handle.
void share(const Handle& handle) {
    require(SetHandleInformation(handle.get(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT));
}

struct Pipe {
    Handle reader;
    Handle writer;
};

/// A pipe that a program writes to.
auto makePipe() -> Pipe {
    constexpr DWORD kSize = 64 * 1024;
    HANDLE reader = nullptr;
    HANDLE writer = nullptr;
    require(CreatePipe(&reader, &writer, nullptr, kSize));
    Pipe pipe { .reader = Handle { reader }, .writer = Handle { writer } };
    share(pipe.writer);
    return pipe;
}

auto openHandle(const std::wstring& name, const DWORD access, const DWORD disposition, const DWORD attributes) -> Handle {
    Handle handle { CreateFileW(name.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, disposition, attributes, nullptr) };
    require(handle.get() == INVALID_HANDLE_VALUE ? FALSE : TRUE);
    share(handle);
    return handle;
}

/// What a program reads. A file instead of a pipe, which nobody has to fill.
auto makeInput(const std::string& text) -> Handle {
    if (text.empty()) {
        return openHandle(L"NUL", GENERIC_READ, OPEN_EXISTING, 0);
    }
    std::array<wchar_t, MAX_PATH + 1> folder {};
    std::array<wchar_t, MAX_PATH + 1> name {};
    require(GetTempPathW(static_cast<DWORD>(folder.size()), folder.data()) == 0 ? FALSE : TRUE);
    require(GetTempFileNameW(folder.data(), L"fbs", 0, name.data()) == 0 ? FALSE : TRUE);
    // The system deletes it when both processes have closed it.
    auto file = openHandle(name.data(), GENERIC_READ | GENERIC_WRITE | DELETE, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE);
    for (std::string_view rest { text }; !rest.empty();) {
        constexpr std::size_t kBlock = std::size_t { 1024 } * 1024;
        DWORD written = 0;
        require(WriteFile(file.get(), rest.data(), static_cast<DWORD>(std::min(rest.size(), kBlock)), &written, nullptr));
        rest.remove_prefix(written);
    }
    require(SetFilePointerEx(file.get(), {}, nullptr, FILE_BEGIN));
    return file;
}

auto compareNames(const std::wstring_view left, const std::wstring_view right) -> int {
    return CompareStringOrdinal(left.data(), static_cast<int>(left.size()), right.data(), static_cast<int>(right.size()), TRUE);
}

/// The environment of this process with `changes`, in the form of the system.
auto makeEnvironmentBlock(const EnvironmentVariables::Changes& changes) -> std::wstring {
    // Names of drives such as `=C:` start with the separator.
    const auto nameOf = [](const std::wstring_view variable) { return variable.substr(0, variable.find(L'=', 1)); };
    std::vector<std::wstring> variables;
    for (const auto& [name, value] : changes) {
        variables.push_back(toWide(name) + L"=" + toWide(value));
    }
    const auto changed = variables.size();
    const std::unique_ptr<wchar_t, decltype(&FreeEnvironmentStringsW)> block { GetEnvironmentStringsW(), &FreeEnvironmentStringsW };
    for (const auto* entry = block.get(); entry != nullptr && *entry != L'\0';) {
        const std::wstring_view variable { entry };
        const auto isChanged = std::ranges::any_of(variables | std::views::take(changed), [&](const std::wstring& other) { return compareNames(nameOf(other), nameOf(variable)) == CSTR_EQUAL; });
        if (!isChanged) {
            variables.emplace_back(variable);
        }
        entry += variable.size() + 1;
    }
    std::ranges::sort(variables, [&](const std::wstring& left, const std::wstring& right) { return compareNames(nameOf(left), nameOf(right)) == CSTR_LESS_THAN; });

    std::wstring result;
    for (const auto& variable : variables) {
        if (!variable.ends_with(L'=')) {
            result.append(variable).push_back(L'\0');
        }
    }
    result.push_back(L'\0');
    return result;
}

/// List of the only handles that a program gets.
class HandleList final {
public:
    NO_COPY_AND_MOVE(HandleList)
    explicit HandleList(std::span<HANDLE> handles) {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size); // Only tells the size.
        m_memory.resize(size);
        require(InitializeProcThreadAttributeList(get(), 1, 0, &size));
        m_isMade = true;
        require(UpdateProcThreadAttribute(get(), 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles.data(), handles.size_bytes(), nullptr, nullptr));
    }
    ~HandleList() {
        if (m_isMade) {
            DeleteProcThreadAttributeList(get());
        }
    }
    [[nodiscard]] auto get() -> LPPROC_THREAD_ATTRIBUTE_LIST { return reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(m_memory.data()); }

private:
    std::vector<std::byte> m_memory;
    bool m_isMade = false;
};

/// A program and those that it starts.
class Process final {
public:
    NO_COPY_AND_MOVE(Process)
    Process(const std::filesystem::path& program, std::wstring commandLine, const ProcessOptions& options, std::array<HANDLE, 3> handles) {
        HandleList list { handles };
        STARTUPINFOEXW startup {};
        startup.StartupInfo.cb = sizeof(startup);
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.StartupInfo.hStdInput = handles[0];
        startup.StartupInfo.hStdOutput = handles[1];
        startup.StartupInfo.hStdError = handles[2];
        startup.lpAttributeList = list.get();

        auto environment = options.variables.empty() ? std::wstring {} : makeEnvironmentBlock(options.variables);
        constexpr DWORD kFlags = CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT;
        PROCESS_INFORMATION information {};
        require(CreateProcessW(program.c_str(), commandLine.data(), nullptr, nullptr, TRUE, kFlags, environment.empty() ? nullptr : environment.data(), options.folder.c_str(), &startup.StartupInfo, &information));
        m_process.reset(information.hProcess);
        const Handle thread { information.hThread };
        // Without a job, which Windows 7 can refuse, only the program itself can be ended.
        m_job.reset(CreateJobObjectW(nullptr, nullptr));
        if (m_job != nullptr && AssignProcessToJobObject(m_job.get(), m_process.get()) == FALSE) {
            m_job.reset();
        }
        ResumeThread(thread.get());
    }
    ~Process() {
        if (!waitFor(0)) {
            terminate();
        }
    }

    /// Whether it has ended, at the latest after `milliseconds`.
    [[nodiscard]] auto waitFor(const DWORD milliseconds) const -> bool { return WaitForSingleObject(m_process.get(), milliseconds) == WAIT_OBJECT_0; }
    /// End everything, and wait until it has ended and closed its files.
    void terminate() const {
        constexpr DWORD kLongest = 5000;
        const auto others = openPrograms();
        if (m_job != nullptr) {
            TerminateJobObject(m_job.get(), EXIT_FAILURE);
        } else {
            TerminateProcess(m_process.get(), EXIT_FAILURE);
        }
        const auto end = GetTickCount64() + kLongest;
        std::ignore = waitFor(kLongest);
        for (const auto& other : others) {
            const auto now = GetTickCount64();
            WaitForSingleObject(other.get(), now < end ? static_cast<DWORD>(end - now) : 0);
        }
    }
    [[nodiscard]] auto exitCode() const -> std::int64_t {
        DWORD code = 0;
        GetExitCodeProcess(m_process.get(), &code);
        return static_cast<std::int32_t>(code); // Negative as in FreeBASIC.
    }

private:
    /// All running programs of the job. Its own count of them can't be used, as
    /// it goes down before they have closed their files.
    [[nodiscard]] auto openPrograms() const -> std::vector<Handle> {
        std::vector<Handle> programs;
        if (m_job == nullptr) {
            return programs;
        }
        constexpr std::size_t kMost = 1000;
        std::vector<ULONG_PTR> memory((sizeof(JOBOBJECT_BASIC_PROCESS_ID_LIST) / sizeof(ULONG_PTR)) + kMost);
        auto* list = reinterpret_cast<JOBOBJECT_BASIC_PROCESS_ID_LIST*>(memory.data());
        // With more programs than fit, it fails after filling the list.
        QueryInformationJobObject(m_job.get(), JobObjectBasicProcessIdList, list, static_cast<DWORD>(memory.size() * sizeof(ULONG_PTR)), nullptr);
        for (const auto id : std::span { &list->ProcessIdList[0], list->NumberOfProcessIdsInList }) {
            if (Handle program { OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(id)) }; program != nullptr) {
                programs.push_back(std::move(program));
            }
        }
        return programs;
    }

    Handle m_process;
    Handle m_job;
};

/// Pass on what is in a pipe, up to the size of `buffer`. False when it is empty.
auto forward(const Handle& pipe, const std::span<char> buffer, const ProcessOptions::Sink& sink) -> bool {
    DWORD available = 0;
    if (PeekNamedPipe(pipe.get(), nullptr, 0, nullptr, &available, nullptr) == FALSE || available == 0) {
        return false;
    }
    DWORD count = 0;
    if (ReadFile(pipe.get(), buffer.data(), std::min(available, static_cast<DWORD>(buffer.size())), &count, nullptr) == FALSE || count == 0) {
        return false;
    }
    if (sink) {
        sink({ buffer.data(), count });
    }
    return true;
}

auto runProcess(const std::filesystem::path& program, std::wstring commandLine, const ProcessOptions& options) -> ProcessResult {
    try {
        auto input = makeInput(options.input);
        auto output = makePipe();
        auto errors = makePipe();
        const Process process { program, std::move(commandLine), options, { input.get(), output.writer.get(), errors.writer.get() } };
        input.reset();
        output.writer.reset();
        errors.writer.reset();

        std::vector<char> buffer(std::size_t { 64 } * 1024);
        while (true) {
            if (options.isCancelled && options.isCancelled()) {
                process.terminate();
                break;
            }
            // Asked before reading, so nothing that was written before the end is missed.
            // Programs that go on in the background can keep the pipes open.
            const auto hasEnded = process.waitFor(0);
            const auto hasOutput = forward(output.reader, buffer, options.output);
            const auto hasErrors = forward(errors.reader, buffer, options.errors);
            if (hasOutput || hasErrors) {
                continue;
            }
            constexpr DWORD kStep = 10;
            if (hasEnded) {
                break;
            }
            std::ignore = process.waitFor(kStep);
        }
        return process.exitCode();
    } catch (const Failure& failure) {
        return std::unexpected(describe(std::error_code { static_cast<int>(failure.code), std::system_category() }));
    }
}

} // namespace

auto fbide::script::runCommand(const std::string& command, const ProcessOptions& options) -> ProcessResult {
    const auto shell = environmentVariable("COMSPEC");
    // The same command line as from `system`, which FreeBASIC uses.
    return runProcess(toPath(shell.empty() ? "C:/Windows/System32/cmd.exe" : shell), L"cmd.exe /c " + toWide(command), options);
}

auto fbide::script::runProgram(const std::filesystem::path& program, const std::string& arguments, const ProcessOptions& options) -> ProcessResult {
    auto file = program;
    file.make_preferred();
    return runProcess(file, L'"' + file.wstring() + L"\" " + toWide(arguments), options);
}
#endif

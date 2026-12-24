//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/library/Process.hpp"
#ifndef _WIN32
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>
#include "script/Paths.hpp"
using namespace fbide::script;

extern char** environ; // NOLINT(*-redundant-declaration)

namespace {

/// A system call that failed. Never leaves this file.
struct Failure {
    int code = errno;
};

/// The result of a system call, which is negative for a failure.
auto require(const int result) -> int {
    if (result < 0) {
        throw Failure {};
    }
    return result;
}

/// Closes a file descriptor.
class Descriptor final {
public:
    explicit Descriptor(const int value = -1)
    : m_value(value) {}
    Descriptor(const Descriptor&) = delete;
    Descriptor(Descriptor&& other) noexcept
    : m_value(std::exchange(other.m_value, -1)) {}
    auto operator=(const Descriptor&) -> Descriptor& = delete;
    auto operator=(Descriptor&& other) noexcept -> Descriptor& {
        std::swap(m_value, other.m_value);
        return *this;
    }
    ~Descriptor() { close(); }

    [[nodiscard]] auto get() const -> int { return m_value; }
    void close() {
        if (m_value >= 0) {
            ::close(std::exchange(m_value, -1));
        }
    }

private:
    int m_value;
};

/// Copy of a descriptor that started programs don't get. It is none of the
/// three standard ones, which are free when the application was started so.
auto keepPrivate(const int value) -> Descriptor {
    constexpr int kFirst = 3;
    return Descriptor { require(fcntl(value, F_DUPFD_CLOEXEC, kFirst)) };
}

struct Pipe {
    Descriptor reader;
    Descriptor writer;
};

/// Held while a pipe isn't private yet, and while a program starts, as another
/// thread can do that at any time.
auto startMutex() -> std::mutex& {
    static std::mutex mutex;
    return mutex;
}

/// Nobody else may get an end. A program that has the one to write would keep
/// the pipe open, and who reads from it would wait until that program ends.
auto makePipe() -> Pipe {
    std::array<int, 2> ends {};
#ifdef __linux__
    require(pipe2(ends.data(), O_CLOEXEC));
#else
    const std::scoped_lock lock { startMutex() };
    require(pipe(ends.data()));
#endif
    const Descriptor reader { ends[0] };
    const Descriptor writer { ends[1] };
    return { .reader = keepPrivate(reader.get()), .writer = keepPrivate(writer.get()) };
}

/// What a program reads. A file instead of a pipe, which nobody has to fill.
auto makeInput(const std::string& text) -> Descriptor {
    if (text.empty()) {
        const Descriptor nothing { require(open("/dev/null", O_RDONLY)) };
        return keepPrivate(nothing.get());
    }
    const std::unique_ptr<std::FILE, int (*)(std::FILE*)> file { std::tmpfile(), &std::fclose };
    if (file == nullptr || std::fwrite(text.data(), 1, text.size(), file.get()) != text.size() || std::fflush(file.get()) != 0) {
        throw Failure {};
    }
    auto input = keepPrivate(fileno(file.get()));
    if (lseek(input.get(), 0, SEEK_SET) < 0) {
        throw Failure {};
    }
    return input;
}

/// The environment of this process with `changes`.
auto makeEnvironmentList(const EnvironmentVariables::Changes& changes) -> std::vector<std::string> {
    std::vector<std::string> variables;
    for (auto** entry = environ; entry != nullptr && *entry != nullptr; entry++) {
        const std::string variable { *entry };
        if (!changes.contains(variable.substr(0, variable.find('=')))) {
            variables.push_back(variable);
        }
    }
    for (const auto& [name, value] : changes) {
        if (!value.empty()) {
            variables.push_back(name + "=" + value);
        }
    }
    return variables;
}

/// Pointers to texts, with the null at the end that C functions expect.
auto toPointers(std::vector<std::string>& texts) -> std::vector<char*> {
    std::vector<char*> pointers;
    pointers.reserve(texts.size() + 1);
    for (auto& text : texts) {
        pointers.push_back(text.data());
    }
    pointers.push_back(nullptr);
    return pointers;
}

/// A program and those that it starts, which form a group.
class Process final {
public:
    NO_COPY_AND_MOVE(Process)
    Process(const std::string& program, std::vector<std::string> arguments, const ProcessOptions& options, const std::array<int, 3>& descriptors) {
        // Everything is made before `fork`. After it, only a few functions are safe.
        auto variables = makeEnvironmentList(options.variables);
        const auto argumentList = toPointers(arguments);
        const auto variableList = toPointers(variables);
        const auto folder = options.folder.string();
        auto report = makePipe();

        m_id = require(startChild());
        if (m_id == 0) {
            setpgid(0, 0);
            std::signal(SIGPIPE, SIG_DFL);
            if (dup2(descriptors[0], STDIN_FILENO) >= 0 && dup2(descriptors[1], STDOUT_FILENO) >= 0 && dup2(descriptors[2], STDERR_FILENO) >= 0 && chdir(folder.c_str()) == 0) {
                execve(program.c_str(), argumentList.data(), variableList.data());
            }
            const int error = errno;
            [[maybe_unused]] const auto written = write(report.writer.get(), &error, sizeof(error));
            _exit(EXIT_FAILURE);
        }
        setpgid(m_id, m_id); // Both do it, as either can be the first.

        // `execve` closes the pipe. Otherwise it has the error.
        report.writer.close();
        int error = 0;
        ssize_t count = 0;
        do {
            count = read(report.reader.get(), &error, sizeof(error));
        } while (count < 0 && errno == EINTR);
        if (count == static_cast<ssize_t>(sizeof(error))) {
            std::ignore = hasEnded(true);
            throw Failure { .code = error };
        }
    }
    ~Process() {
        if (!m_status) {
            terminate();
        }
    }

    [[nodiscard]] auto hasEnded(const bool isWaiting = false) -> bool {
        while (!m_status) {
            int status = 0;
            const auto result = waitpid(m_id, &status, isWaiting ? 0 : WNOHANG);
            if (result == m_id) {
                m_status = status;
            } else if (result < 0 && errno != EINTR) {
                m_status = 0; // Somebody else has waited for it.
            } else if (!isWaiting) {
                return false;
            }
        }
        return true;
    }
    void terminate() {
        kill(-m_id, SIGKILL);
        std::ignore = hasEnded(true);
    }
    /// For a signal the same number as from a shell.
    [[nodiscard]] auto exitCode() const -> std::int64_t {
        constexpr int kSignal = 128;
        const auto status = m_status.value_or(0);
        return WIFSIGNALED(status) ? kSignal + WTERMSIG(status) : WEXITSTATUS(status);
    }

private:
    [[nodiscard]] static auto startChild() -> pid_t {
        const std::scoped_lock lock { startMutex() };
        return fork();
    }

    pid_t m_id = 0;
    std::optional<int> m_status;
};

/// Pass on what is in a pipe, up to the size of `buffer`. False when it is empty.
auto forward(pollfd& pipe, const std::span<char> buffer, const ProcessOptions::Sink& sink) -> bool {
    if (pipe.fd < 0 || pipe.revents == 0) {
        return false;
    }
    const auto count = read(pipe.fd, buffer.data(), buffer.size());
    if (count <= 0) {
        if (count == 0 || errno != EINTR) {
            pipe.fd = -1; // `poll` skips it from now on.
        }
        return false;
    }
    if (sink) {
        sink({ buffer.data(), static_cast<std::size_t>(count) });
    }
    return true;
}

auto runProcess(const std::string& program, std::vector<std::string> arguments, const ProcessOptions& options) -> ProcessResult {
    try {
        auto input = makeInput(options.input);
        auto output = makePipe();
        auto errors = makePipe();
        Process process { program, std::move(arguments), options, { input.get(), output.writer.get(), errors.writer.get() } };
        input.close();
        output.writer.close();
        errors.writer.close();

        std::vector<char> buffer(std::size_t { 64 } * 1024);
        constexpr nfds_t kPipes = 2;
        std::array<pollfd, kPipes> pipes { pollfd { .fd = output.reader.get(), .events = POLLIN, .revents = 0 }, pollfd { .fd = errors.reader.get(), .events = POLLIN, .revents = 0 } };
        while (true) {
            if (options.isCancelled && options.isCancelled()) {
                process.terminate();
                break;
            }
            // Asked before reading, so nothing that was written before the end is missed.
            // Programs that go on in the background can keep the pipes open.
            const auto hasEnded = process.hasEnded();
            constexpr int kStep = 10;
            for (auto& pipe : pipes) {
                pipe.revents = 0;
            }
            poll(pipes.data(), kPipes, hasEnded ? 0 : kStep);
            const auto hasOutput = forward(pipes[0], buffer, options.output);
            const auto hasErrors = forward(pipes[1], buffer, options.errors);
            if (hasEnded && !hasOutput && !hasErrors) {
                break;
            }
        }
        return process.exitCode();
    } catch (const Failure& failure) {
        return std::unexpected(describe(std::error_code { failure.code, std::generic_category() }));
    }
}

} // namespace

auto fbide::script::runCommand(const std::string& command, const ProcessOptions& options) -> ProcessResult {
    return runProcess("/bin/sh", { "sh", "-c", command }, options);
}

auto fbide::script::runProgram(const std::filesystem::path& program, const std::string& arguments, const ProcessOptions& options) -> ProcessResult {
    auto list = splitArguments(arguments);
    list.insert(list.begin(), program.string());
    return runProcess(program.string(), std::move(list), options);
}
#endif

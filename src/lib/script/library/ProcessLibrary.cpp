//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Environment.hpp"
#include "script/library/Files.hpp"
#include "script/library/Library.hpp"
#include "script/library/Process.hpp"
#include "script/library/System.hpp"
using namespace fbide::script;

namespace {

/// Run in the context of the script, and print what the program writes.
auto makeOptions(Call& call) -> ProcessOptions {
    const auto print = [&call](const std::string_view text) { call.print(text); };
    return {
        .folder = call.folder(),
        .variables = call.state<EnvironmentVariables>().changes(),
        .output = print,
        .errors = print,
        .isCancelled = [&call] { return call.isCancelled(); },
    };
}

/// Exit codes are only returned. Not being able to start is a failure.
auto toStatus(const ProcessResult& result, const std::string& name) -> Status {
    if (!result) {
        return failure("start " + quote(name), result.error(), -1);
    }
    return { .code = *result, .isFailure = false };
}

auto shell(Call& call, const std::string& command) -> Status {
    return toStatus(runCommand(command, makeOptions(call)), command);
}

auto execute(Call& call, const std::string& program, const std::string& arguments) -> Status {
    const auto file = findProgram(program, call.folder(), call.state<EnvironmentVariables>().get("PATH"));
    return toStatus(file ? runProgram(*file, arguments, makeOptions(call)) : std::unexpected(std::string { "no such program" }), program);
}

/// A pipe is a text here: the output of a command that has ended, or the input
/// of one that starts when the pipe is closed. So neither side waits for the other.
auto openPipe(Call& call, const std::string& command, const std::string& mode, const std::int64_t number) -> Status {
    auto& files = call.state<Files>();
    if (const auto reason = files.whyNotFree(number)) {
        return failure("open a pipe to " + quote(command), *reason);
    }
    if (mode == "output") {
        files.add(number, {
                              .name = command,
                              .file = ScriptFile::fromText({}, ScriptFile::Access::Write),
                              .receiver = [&call, command](const std::string& text) {
                                  auto options = makeOptions(call);
                                  options.input = text;
                                  return toStatus(runCommand(command, options), command);
                              },
                          });
        return {};
    }
    std::string text;
    auto options = makeOptions(call);
    options.output = [&](const std::string_view part) { call.append(text, part); };
    if (const auto status = toStatus(runCommand(command, options), command); status.isFailure) {
        return status;
    }
    files.add(number, { .name = command, .file = ScriptFile::fromText(std::move(text), ScriptFile::Access::Read) });
    return {};
}

} // namespace

void fbide::script::addProcessLibrary(Environment& environment) {
    environment.function("Shell", { "command" }, &shell);
    environment.function("Exec", { "program", "arguments" }, &execute);
    environment.function("Chain", { "program" }, [](Call& call, const std::string& program) { return execute(call, program, ""); });
    environment.statement("Open Pipe", { "command", "mode", "number" }, &openPipe);
    environment.setErrAfter({ "Open Pipe" });
}

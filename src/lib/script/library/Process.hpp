//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include <expected>
#include "script/library/System.hpp"

namespace fbide::script {

struct ProcessOptions {
    using Sink = std::function<void(std::string_view)>;

    std::filesystem::path folder {};            ///< Where the program starts. Absolute.
    EnvironmentVariables::Changes variables {}; ///< Added to the environment of this process.
    std::string input {};                       ///< What the program can read.
    Sink output {};                             ///< Gets what it writes, while it runs.
    Sink errors {};                             ///< The same for its error output.
    /// Ends the program, and those it started, soon after this returns true.
    std::function<bool()> isCancelled {};
};

/// The exit code, or the reason why a program couldn't be started.
using ProcessResult = std::expected<std::int64_t, std::string>;

/// Run a command in the shell of the system, and wait for it. Starts no thread.
[[nodiscard]] auto runCommand(const std::string& command, const ProcessOptions& options) -> ProcessResult;

/// Run a program, given by its absolute path, and wait for it.
[[nodiscard]] auto runProgram(const std::filesystem::path& program, const std::string& arguments, const ProcessOptions& options) -> ProcessResult;

/// File of a program. A name without a folder is looked for in `folder`, then in
/// the folders of `searchPath`, which has the form of the variable `PATH`.
[[nodiscard]] auto findProgram(std::string_view name, const std::filesystem::path& folder, std::string_view searchPath) -> std::optional<std::filesystem::path>;

/// Split a command line for systems where programs get a list of arguments.
/// Quotes keep spaces together, and `\` takes the next quote or `\` as it is.
[[nodiscard]] auto splitArguments(std::string_view text) -> std::vector<std::string>;

} // namespace fbide::script

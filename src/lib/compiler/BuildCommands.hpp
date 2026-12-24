//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "workspace/Project.hpp"

namespace fbide {
class ConfigManager;

/// The commands of a project before and after its build, as they will run: for the chosen target,
/// and with the tags replaced.
struct BuildCommands final {
    using Variable = std::pair<wxString, wxString>;

    wxString before {}; ///< Empty for none.
    wxString after {};
    std::filesystem::path directory {}; ///< Folder to run them in, which is that of the project.
    /// Name and value of what they find in the environment, besides that of FBIde.
    std::vector<Variable> variables {};

    [[nodiscard]] static auto forProject(const Project& project, const FbcSystem& system, const ConfigManager& config) -> BuildCommands;

    [[nodiscard]] auto empty() const -> bool { return before.empty() && after.empty(); }
};

#ifdef __WXMSW__
/// For a command and for the value of a variable. With more than 8191 characters cmd ignores the one
/// and takes the other as empty, both with 0 as the exit code. Some are ours, see `makeShellCall`.
inline constexpr std::size_t kMaxCommandLength = 8000;
#endif

/// How to run a command in the shell of the system, see `AsyncProcess::execShell`.
struct ShellCall final {
    wxString commandLine;
    wxEnvVariableHashMap environment; ///< All of it.
};

/// Run `command` with `variables` added to the environment of FBIde. What it writes to its error
/// stream goes to the output, so that the order is right.
[[nodiscard]] auto makeShellCall(const wxString& command, const std::vector<BuildCommands::Variable>& variables) -> ShellCall;

} // namespace fbide

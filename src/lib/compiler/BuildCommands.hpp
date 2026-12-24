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

    /// Those of `variables` whose values decide what `command` does, and most values come from the
    /// `.fbp`. That is each one that it names. On Windows also any with a character such as `&`, as
    /// cmd puts the value into the command before it looks for these, and a script may use it.
    [[nodiscard]] auto variablesFor(const wxString& command) const -> std::vector<Variable>;

    /// What the user has to agree to: a text for each command, with the values of its variables.
    /// They are one text, as a value that is harmless for one command may not be so for another.
    [[nodiscard]] auto textsToAgree() const -> std::vector<wxString>;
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

/// `text` with everything visible that could hide a part of it: many spaces in a row, line ends, and
/// characters without a look of their own.
[[nodiscard]] auto showHidden(const wxString& text) -> wxString;

/// Whether the user has agreed to run each of `texts` for the project file `project`. Compares the
/// whole text. `store` is `ConfigManager::agreedCommandsPath`.
[[nodiscard]] auto isAgreed(const std::filesystem::path& store, const std::filesystem::path& project, const std::vector<wxString>& texts) -> bool;

/// Remember that the user has agreed. When that fails, the question comes again.
void rememberAgreed(const std::filesystem::path& store, const std::filesystem::path& project, const std::vector<wxString>& texts);

} // namespace fbide

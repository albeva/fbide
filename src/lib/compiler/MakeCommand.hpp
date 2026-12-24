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

/// Where the settings of FBIde have the make to use: a path, or a name to search for. Empty has it found.
inline constexpr auto kMakeProgramKey = "build.make";

/// The make to use, with its full path. Empty when it isn't there. The names it is searched by, in the folders
/// of `PATH`, are `make`, `mingw32-make` as MinGW calls it, and `gmake` as it is called where `make` is another one.
[[nodiscard]] auto findMake(ConfigManager& config) -> std::filesystem::path;

/// A call of make for a project that has a makefile. It runs in the root of the project.
struct MakeCommand final {
    enum class Purpose : std::uint8_t {
        Build,
        Run,
        Clean,
    };

    std::filesystem::path program;
    std::vector<wxString> arguments {};

    /// For the chosen target of `project` and a compiler for `system`.
    [[nodiscard]] static auto forProject(
        const Project& project, const FbcSystem& system, const ConfigManager& config, std::filesystem::path program, Purpose purpose
    ) -> MakeCommand;

    /// As a command for `makeShellCall`.
    [[nodiscard]] auto toShell() const -> wxString;

    /// The arguments as the parameters of a program that FBIde runs.
    [[nodiscard]] auto toParameters() const -> wxString;
};

} // namespace fbide

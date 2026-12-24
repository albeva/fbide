//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "utils/Identifier.hpp"

namespace fbide {

/// The way a project is built. The user picks one, see `ProjectOptions`.
enum class BuildProfile : std::uint8_t {
    Debug,
    Release,
};
/// Names in the `.fbp` and in `options.ini`, by the value of `BuildProfile`.
inline constexpr std::array<const char*, 2> kBuildProfileNames { "debug", "release" };

/// The system a project is built for, which need not be the one FBIde runs on.
enum class BuildPlatform : std::uint8_t {
    Windows,
    Linux,
    MacOS,
    Dos,
    FreeBSD,
};
/// Names in the `.fbp`, by the value of `BuildPlatform`.
inline constexpr std::array<const char*, 5> kBuildPlatformNames { "windows", "linux", "macos", "dos", "freebsd" };

/// Settings that can differ between platforms and profiles. A text that is empty
/// is not set. Paths are relative to the project root, with '/' as separator.
struct BuildLayer final {
    enum class Subsystem : std::uint8_t {
        Console,
        Gui,
    };

    wxString name {};                        ///< Name of the output, without folder and extension.
    wxString output {};                      ///< Folder of the output.
    std::optional<Subsystem> subsystem {};   ///< Window type on Windows.
    std::vector<wxString> defines {};        ///< `NAME` or `NAME=value`.
    std::vector<wxString> includes {};       ///< Folders to search for included files.
    std::vector<wxString> libraries {};      ///< Names of libraries, as for `-l`.
    std::vector<wxString> libraryPaths {};   ///< Folders to search for libraries.
    wxString flags {};                       ///< Flags for fbc, as on the command line.
    wxString linkerFlags {};                 ///< Options for the linker, as for `-Wl`.
    wxString assemblerFlags {};              ///< Options for the assembler, as for `-Wa`.
    wxString cFlags {};                      ///< Options for the C compiler, as for `-Wc`.
    wxString before {};                      ///< Shell command to run before the build.
    wxString after {};                       ///< Shell command to run after the build.
    wxString runDir {};                      ///< Folder to run the program in.
    std::vector<wxString> publicIncludes {}; ///< Include folders for projects that use this one.
    std::vector<wxString> publicDefines {};  ///< Defines for projects that use this one.

    auto operator==(const BuildLayer&) const -> bool = default;
};

/// Another project that must be built first.
struct BuildDependency final {
    using Id = IdentifierBase<BuildDependency, IdKind::Random>;

    Id id;         ///< Key in the `.fbp`.
    wxString path; ///< Its `.fbp`: absolute, or relative to the project root.

    auto operator==(const BuildDependency&) const -> bool = default;
};

/**
 * How to build a project: the `[build]` and `[dependencies]` sections of the
 * `.fbp`. The main file is not here, as `Project` has to follow it when files
 * are removed; see `Project::setMainFile`.
 *
 * The values a new `BuildSettings` has are part of the file format: only what
 * differs from them is stored.
 */
struct BuildSettings final {
    enum class OutputType : std::uint8_t {
        Executable,
        StaticLibrary,
        DynamicLibrary,
    };

    OutputType type = OutputType::Executable;
    bool oneCall = false; ///< Build all modules with a single call of fbc.

    BuildLayer all {}; ///< Applies always.
    /// Applies to one platform, by the value of `BuildPlatform`.
    std::array<BuildLayer, kBuildPlatformNames.size()> platforms {};
    /// Applies to one profile, by the value of `BuildProfile`.
    std::array<BuildLayer, kBuildProfileNames.size()> profiles { BuildLayer { .flags = "-g -exx" }, BuildLayer { .flags = "-O 2" } };

    std::vector<BuildDependency> dependencies {};

    auto operator==(const BuildSettings&) const -> bool = default;
};

} // namespace fbide

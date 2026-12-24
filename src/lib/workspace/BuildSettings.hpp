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

/// The system that a compiler makes programs for, which need not be the one FBIde runs on.
/// See `parseFbcSystem`.
struct FbcSystem final {
    enum class Family : std::uint8_t {
        Windows,
        Linux,
        MacOS,
        Dos,
        FreeBSD,
    };

    wxString name; ///< As fbc calls it, such as `win64` or `linux-x86_64`.
    Family family;

    auto operator==(const FbcSystem&) const -> bool = default;
};

/// The settings that a target can have for itself, and that *Default* has for all of them.
/// What is empty is not set. Paths are relative to the project root, with '/' as separator.
struct TargetSettings final {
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
    wxString flagsOff {};                    ///< Flags of *Default* that a target turns off. Always empty in *Default*.
    wxString linkerFlags {};                 ///< Options for the linker, as for `-Wl`.
    wxString assemblerFlags {};              ///< Options for the assembler, as for `-Wa`.
    wxString cFlags {};                      ///< Options for the C compiler, as for `-Wc`.
    wxString before {};                      ///< Shell command to run before the build.
    wxString after {};                       ///< Shell command to run after the build.
    wxString runDir {};                      ///< Folder to run the program in.
    std::vector<wxString> publicIncludes {}; ///< Include folders for projects that use this one.
    std::vector<wxString> publicDefines {};  ///< Defines for projects that use this one.
    // For make:
    wxString makefile {};                   ///< Path of the makefile. Unset, make looks for one in the project root.
    std::vector<wxString> makeArguments {}; ///< Such as `NAME=value` or `-j4`. `<$fbc>` stands for the compiler.
    wxString makeBuild {};                  ///< Rules to build with, separated by spaces. Unset, the first of the makefile.
    wxString makeRun {};                    ///< Rules to run the program with. Unset, FBIde starts the output.
    wxString makeClean {};                  ///< Rules to clean with. Unset, `kDefaultCleanRule`.

    auto operator==(const TargetSettings&) const -> bool = default;
};

inline constexpr auto kDefaultCleanRule = "clean";

/// The argument that has a makefile use the compiler that the user chose in FBIde. Makefiles for FreeBASIC
/// call it `$(FBC)`.
inline constexpr auto kCompilerForMake = "FBC=<$fbc>";

/// A way to build the project, such as Debug or Release.
struct BuildTarget final {
    using Id = IdentifierBase<BuildTarget, IdKind::Random>;

    Id id;         ///< Stays when the target is renamed. Invalid stands for *Default*, which isn't a `BuildTarget`.
    wxString name; ///< Unique, ignoring case. Can be the name of a folder.
    TargetSettings settings {};

    auto operator==(const BuildTarget&) const -> bool = default;
};

/// What is called *Default*, where a target has its name or id.
inline constexpr auto kDefaultTargetName = "Default";
inline constexpr auto kDefaultTargetKey = "default";

/// Another project that must be built first.
struct BuildDependency final {
    using Id = IdentifierBase<BuildDependency, IdKind::Random>;

    Id id;         ///< Key in the `.fbp`.
    wxString path; ///< Its `.fbp`: absolute, or relative to the project root.

    auto operator==(const BuildDependency&) const -> bool = default;
};

/**
 * How to build a project: the `[build]`, `[targets]` and `[dependencies]` sections of
 * the `.fbp`. The main file is not here, as `Project` has to follow it when files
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

    /// What builds it.
    enum class Method : std::uint8_t {
        Steps,    ///< FBIde, which compiles only what has changed.
        OneCall,  ///< A single call of fbc with all modules.
        MainFile, ///< A single call of fbc with nothing but the main file, which brings in the others.
        Makefile, ///< make
    };

    OutputType type = OutputType::Executable;
    Method method = Method::Steps;
    /// Whether the `#cmdline` directives in the main file count. Only for a single call of fbc. In steps, fbc
    /// uses those of each module for that one.
    bool useCmdline = true;

    TargetSettings defaults {};          ///< *Default*, which all targets inherit.
    std::vector<BuildTarget> targets {}; ///< In the order in which the user sees them.

    std::vector<BuildDependency> dependencies {}; ///< In the order of their paths, see `sortDependencies`.

    auto operator==(const BuildSettings&) const -> bool = default;

    /// Whether fbc gets all of the project at once, so `#cmdline` in the main file is about the whole.
    [[nodiscard]] auto isSingleCall() const -> bool { return method == Method::OneCall || method == Method::MainFile; }

    /// The target with this `id`; null for *Default*, and when there is none.
    [[nodiscard]] auto findTarget(BuildTarget::Id id) const -> const BuildTarget*;
    /// The id of the target that is called `name`, ignoring case. Invalid when there is none.
    [[nodiscard]] auto findTargetId(const wxString& name) const -> BuildTarget::Id;

    /// Whoever changes the dependencies of a project calls this. The file has them in the
    /// order of their ids, which mean nothing, so the order has to come from the paths.
    void sortDependencies();

    /// An id for a new target.
    [[nodiscard]] auto makeTargetId() const -> BuildTarget::Id;
};

/// The settings of a new project, with the targets Debug and Release.
[[nodiscard]] auto makeNewProjectSettings() -> BuildSettings;

/// What a target with its `own` settings uses. A text is the own one when that is set, and the
/// own entries of a list come after those of `defaults`. For the flags see `combineFlags`.
[[nodiscard]] auto combineSettings(const TargetSettings& defaults, const TargetSettings& own) -> TargetSettings;

/// `defaults` without the ones that `own` defines too, as fbc takes the first with a name.
[[nodiscard]] auto inheritedDefines(const std::vector<wxString>& defaults, const std::vector<wxString>& own) -> std::vector<wxString>;

/// What a build of `target`, or of *Default* when there is no such target, uses for a
/// `system`: the combined settings with the tags `<$target>`, `<$system>` and `<$name>` replaced.
/// The result has always a name, which is `defaultName` when none is set.
[[nodiscard]] auto resolveSettings(
    const BuildSettings& settings, BuildTarget::Id target, const wxString& system, const wxString& defaultName
) -> TargetSettings;

/// The arguments that `settings`, from `resolveSettings`, mean for fbc. Without those
/// for the output, which depend on more than these.
[[nodiscard]] auto makeArguments(const TargetSettings& settings, FbcSystem::Family family) -> std::vector<wxString>;

} // namespace fbide

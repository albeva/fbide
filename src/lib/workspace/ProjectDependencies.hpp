//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "BuildSettings.hpp"
#include "Project.hpp"
#include "compiler/BuildRecord.hpp"

namespace fbide {
class Value;

/// Why a project that another one uses can't be built.
struct DependencyProblem final {
    /// The `.fbp` files that lead to it, from the project that was asked for. The last one can't be
    /// loaded, or is one of those before it, so that they use each other.
    std::vector<std::filesystem::path> files;
    std::optional<ProjectFile::Error> error {}; ///< None for projects that use each other.
};

/// The text to show for `problem`, in the language of `locale`.
[[nodiscard]] auto describeProblem(const DependencyProblem& problem, const Value& locale) -> wxString;

/**
 * The projects that another one uses, directly or through others, as a build of that needs them:
 * with the target that has the same name, and with its compiler configuration. Nobody else sees
 * them. They have no session, don't know their `options.ini`, and never write to a file.
 */
struct ProjectDependencies final {
    std::vector<std::unique_ptr<const Project>> projects {}; ///< Each once, and after the ones that it uses.
    std::vector<const Project*> used {};                     ///< Those that are used directly, without the ones that have a problem.
    std::vector<DependencyProblem> problems {};
    std::vector<FileState> states {}; ///< What the file of each of `projects` was like before it was read.

    /// Load what `user` needs if it had these `dependencies`.
    [[nodiscard]] static auto load(const Project& user, const std::vector<BuildDependency>& dependencies) -> ProjectDependencies;

    /// Whether loading them again would give the same, as long as nothing changes in their user.
    [[nodiscard]] auto isCurrent() const -> bool;

private:
    class Loader;
};

} // namespace fbide

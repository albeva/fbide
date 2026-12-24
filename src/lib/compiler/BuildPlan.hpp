//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "BuildRecord.hpp"

namespace fbide {
class ConfigManager;

/// Why something has to be made.
struct BuildReason final {
    const char* key = ""; ///< Key of the text in the locale section `project/build/reasons`.
    wxString file {};     ///< What stands for `{file}` in it: a path as in the `.fbp`.
};

/// Compile one module to an object file.
struct CompileStep final {
    Project::Node::Id module;
    std::filesystem::path source;
    std::filesystem::path object {};
    wxString command {};
    BuildReason reason {};
};

/// Link all objects to the program or library.
struct LinkStep final {
    std::filesystem::path output;
    std::filesystem::path importLibrary {}; ///< Empty when there is none.
    wxString command {};
    BuildReason reason {};
    std::map<wxString, std::uint64_t> libraries {}; ///< As in `RecordedOutput`.
};

/// What a build has to do.
struct BuildPlan final {
    std::filesystem::path directory;                     ///< Folder to run the commands in.
    std::vector<CompileStep> compile;                    ///< In any order. When one of them fails, don't link.
    std::optional<LinkStep> link;                        ///< None when the output is up to date.
    wxString unreadable;                                 ///< See `CompileCommand::findUnreadable`. When there is one, don't build.
    std::int64_t started = 0;                            ///< Files with a time before this one did not change since.
    std::unordered_map<wxString, std::size_t> fileIndex; ///< `spellingKey` of each of `BuildRecord::files`.
};

/// Find out what has to be made to bring the output of `project` for `target` up to date,
/// when it is built in more than one call of fbc. `modules` and `main` are as for
/// `CompileJob::forProject`. Removes from `record` what the plan makes again.
///
/// Creates the build folder, and accesses each file once. Reads those that have another
/// time or size than in the record.
[[nodiscard]] auto planBuild(
    const Project& project, std::vector<const Project::Node*> modules, const Project::Node* main,
    const BuildTarget& target, const ConfigManager& config, BuildRecord& record
) -> BuildPlan;

/// Add the object that `step` has made to `record`. `includes` are the files that the compiler
/// has read, see `parseFbcIncludes`. When a file could have changed since the build was
/// planned, the module is left out and so compiled again the next time.
///
/// False when there is no new object, which is an error although fbc reported none.
[[nodiscard]] auto finishCompile(
    BuildPlan& plan, const CompileStep& step, const std::vector<std::filesystem::path>& includes, BuildRecord& record
) -> bool;

/// Add the output that the link step of `plan` has made to `record`. False when there is none.
[[nodiscard]] auto finishLink(const BuildPlan& plan, BuildRecord& record) -> bool;

/// Keep every other FBIde from building in `folder`, as long as the result exists. Null when
/// one does that now. Two compilers would write the same objects.
[[nodiscard]] auto lockBuildFolder(const std::filesystem::path& folder) -> std::unique_ptr<wxSingleInstanceChecker>;

} // namespace fbide

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "BuildRecord.hpp"
#include "BuildTask.hpp"
#include "FbcOutput.hpp"

namespace fbide {
class ConfigManager;

/// Why something has to be made.
struct BuildReason final {
    /// Key of the text in the locale section `project/build/reasons`. `compiled`, for a link after
    /// compiling, has none, as the user sees that.
    const char* key = "";
    wxString file {}; ///< What stands for `{file}` in it: a path as in the `.fbp`.
};

/// Compile one module, or a resource script, to an object file.
struct CompileStep final {
    Project::Node::Id module;
    std::filesystem::path source;
    std::filesystem::path object {};
    wxString command {};
    BuildReason reason {};
    bool isResource = false;
};

/// Link all objects to the program or library.
struct LinkStep final {
    std::filesystem::path output;
    std::filesystem::path importLibrary {}; ///< Empty when there is none.
    wxString command {};
    BuildReason reason {};
    std::map<wxString, std::uint64_t> libraries {}; ///< As in `RecordedOutput`.
    LinkedObjects objects {};                       ///< For `parseLinkerLine`.
    wxString after {};                              ///< The command after the build. With another one, link again.
};

/// All that `planBuild` has to know of a project. So that can be done in the background, while
/// the user changes the project or closes it.
struct BuildRequest final {
    std::filesystem::path directory;         ///< Folder to run the commands in.
    std::filesystem::path buildFolder;       ///< See `Project::getBuildFolder`.
    std::filesystem::path compiler;          ///< The compiler, whose file is compared.
    std::vector<CompileStep> steps;          ///< One for each module and resource script, still without a reason.
    LinkStep link;                           ///< Also without one, and with 0 for each library.
    std::unordered_set<wxString> written {}; ///< The `spellingKey` of each file that the build writes.
    wxString unreadable {};                  ///< See `CompileCommand::findUnreadable`. When there is one, don't build.
};

/// What a build has to do.
struct BuildPlan final {
    std::filesystem::path directory;                     ///< Folder to run the commands in.
    std::vector<CompileStep> compile;                    ///< In any order. When one of them fails, don't link.
    std::optional<LinkStep> link;                        ///< None when the output is up to date.
    std::int64_t started = 0;                            ///< Files with a time before this one did not change since.
    std::unordered_map<wxString, std::size_t> fileIndex; ///< `spellingKey` of each of `BuildRecord::files`.
    std::vector<FileState> fileStates;                   ///< What each of them was like when its hash was made.
};

/// Describe a build of `project` for `system` in more than one call of fbc. `modules` and `main` are as for
/// `CompileJob::forProject`, and the resource scripts are added to them. Doesn't access any file.
///
/// `written` has the `spellingKey` of each file that the build writes, see `findWrittenFiles`. They don't count
/// as changes in a library folder: two projects that search the same one would link again for ever.
[[nodiscard]] auto describeBuild(
    const Project& project, std::vector<const Project::Node*> modules, const Project::Node* main,
    const FbcSystem& system, const ConfigManager& config, std::unordered_set<wxString> written = {}
) -> BuildRequest;

/// Find out what has to be made to bring the output up to date. Removes from `record` what the plan makes again.
///
/// Creates the build folder, and accesses each file once. Reads those that have another
/// time or size than in the record. That can take seconds, so FBIde has a `BackgroundWorker` do it, and
/// also what `finishCompile` and `finishLink` do. When `isStopped` becomes true, the plan isn't complete, and
/// neither is `record`.
[[nodiscard]] auto planBuild(BuildRequest request, BuildRecord& record, const std::atomic_bool& isStopped) -> BuildPlan;

/// Add the object that `step` has made to `record`. `includes` are the files that the compiler
/// has read, see `parseFbcIncludes` and `findResourceFiles`. When a file was written since the build was planned, also
/// with the same content, the module is left out and so compiled again the next time.
///
/// False when there is no new object, which is an error although fbc reported none.
[[nodiscard]] auto finishCompile(
    BuildPlan& plan, const CompileStep& step, const std::vector<std::filesystem::path>& includes, BuildRecord& record
) -> bool;

/// Add the output that the link step of `plan` has made to `record`. False when there is no new one.
[[nodiscard]] auto finishLink(const BuildPlan& plan, BuildRecord& record) -> bool;

/// The time for `CompileJob::started` when a build in one call starts now. Creates the build folder
/// `folder`.
[[nodiscard]] auto startOneCall(const std::filesystem::path& folder) -> std::int64_t;

/// Add the output of `job`, which built a project with one call, to its record. So `cleanBuild`
/// knows it. What the record says about modules stays. False when there is no new output.
[[nodiscard]] auto recordOutput(const CompileJob& job) -> bool;

/// Compile only `module` of `project`, to see its errors. Doesn't touch what a build has made. `main`
/// is the main file, or null.
[[nodiscard]] auto makeCheck(
    const Project& project, const Project::Node& module, const Project::Node* main, const FbcSystem& system
) -> CompileJob;

/// What `cleanBuild` has left.
struct CleanResult final {
    std::filesystem::path failed {}; ///< Could not be deleted. Then the record stays, so that it can be tried again.
    std::filesystem::path kept {};   ///< Has the name of the output, but isn't what the last build has made.
};

/// Where the files of a build are.
struct BuiltFiles final {
    std::filesystem::path root; ///< Of the project.
    std::filesystem::path buildFolder;
    std::filesystem::path output;
    std::filesystem::path importLibrary;

    /// Those of `project` for `system`, with the chosen target.
    [[nodiscard]] static auto of(const Project& project, const FbcSystem& system) -> BuiltFiles;
};

/// Delete what builds have made: objects, record and output. Nothing else: a file that has the name of
/// the output only goes when its time and size are those in the record, as the name comes from the
/// `.fbp`, which may be from someone else. The caller has the lock.
[[nodiscard]] auto cleanBuild(const BuiltFiles& files) -> CleanResult;

/// Keep every other FBIde from building in `folder`, as long as the result exists. Null when
/// one does that now. Two compilers would write the same objects.
[[nodiscard]] auto lockBuildFolder(const std::filesystem::path& folder) -> std::unique_ptr<wxSingleInstanceChecker>;

} // namespace fbide

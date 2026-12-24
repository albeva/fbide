//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "CompileCommand.hpp"
#include "workspace/Project.hpp"

namespace fbide {
class ConfigManager;

/**
 * Asks fbc which `#cmdline` directives of a main file count. That takes conditions, macros, and included
 * files into account, so only fbc can tell. It reads the source, but doesn't compile it.
 *
 * **Threading:** UI thread only, fbc is asynchronous.
 */
class SourceQuery final {
public:
    NO_COPY_AND_MOVE(SourceQuery)

    /// Called once, from the event loop. May destroy the query. When fbc could not read all of the source, it
    /// gets what fbc knew until then. The build shows the error.
    using Callback = std::function<void(SourceOptions options)>;

    SourceQuery() = default;
    /// The callback isn't called any more then. fbc ends by itself soon.
    ~SourceQuery();

    /// Ask for the `main` file of `project`, for its chosen target and a compiler for `system`.
    void start(const Project& project, const Project::Node& main, const FbcSystem& system, const ConfigManager& config, Callback onDone);

    /// What fbc gets, besides the file to write to.
    [[nodiscard]] static auto makeCommand(const Project& project, const Project::Node& main, const FbcSystem& system) -> CompileCommand;

private:
    std::shared_ptr<Callback> m_onDone; ///< Shared with the process. Empty when nobody waits any more.
};

} // namespace fbide

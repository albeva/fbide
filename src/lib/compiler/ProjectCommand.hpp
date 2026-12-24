//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"

namespace fbide {
class ConsoleBuildView;
class Context;

/**
 * The commands `fbide build`, `fbide run` and `fbide clean` for a project. They do the same as Build,
 * Build & Run and Clean in the window, with the same settings, but write to the console and open no window.
 *
 * **Owned by:** `App`.
 * **Threading:** UI thread only. Needs the event loop, as builds are asynchronous.
 */
class ProjectCommand final {
public:
    NO_COPY_AND_MOVE(ProjectCommand)

    enum class Action : std::uint8_t {
        Build,
        Run, ///< Builds it first.
        Clean,
    };
    /// The action with this name on the command line.
    [[nodiscard]] static auto parseAction(const wxString& name) -> std::optional<Action>;

    struct Options final {
        Action action = Action::Build;
        wxString file;          ///< The `.fbp`.
        wxString target {};     ///< Name of the target. Empty for the one that is chosen in the window.
        bool isVerbose = false; ///< Write each call of the compiler too.
    };

    /// `onEnd` gets the exit code for FBIde: that of the program for `Action::Run`, else whether it has worked.
    ProjectCommand(Context& ctx, Options options, std::function<void(int exitCode)> onEnd);

    /// Start it. `onEnd` is called later from the event loop, or at once when the project can't be used.
    void start();

    /// The user wants it to end, with Ctrl+C. A program that runs has got that too, and ends when it wants.
    void interrupt() const;

private:
    /// Read the project. Tells the user when it can't be used.
    [[nodiscard]] auto open() const -> bool;

    /// End when nothing runs any more.
    void checkEnd();

    [[nodiscard]] auto getExitCode() const -> int;

    Context& m_ctx;
    Options m_options;
    std::function<void(int)> m_onEnd;
    ConsoleBuildView* m_view; ///< Owned by the `CompilerManager`.
};

} // namespace fbide

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include <chrono>
#include "FbcOutput.hpp"

namespace fbide {
class Context;
class Document;
class ProjectBase;
struct ResolvedCompilerConfig;

/// Seconds since `start` with one decimal, for the user.
[[nodiscard]] auto describeTime(std::chrono::steady_clock::time_point start) -> wxString;

/// The messages in `lines`, which a compiler wrote that ran in `directory`. Those about a
/// file that isn't there have the whole line as text. Leaves out empty lines. Knows those of
/// resource compilers, too.
[[nodiscard]] auto readMessages(const wxArrayString& lines, const std::filesystem::path& directory) -> std::vector<FbcMessage>;

/// Shows the user how one build goes, also of several projects: its messages in the output list, the
/// versions in the log, and the outcome in the status bar.
class BuildReport final {
public:
    /// For a build of the open `project`, or of the standalone file `source` in it.
    BuildReport(Context& ctx, const ProjectBase& project, const Document* source);

    /// Empty the output list and the log. Does nothing when the build has started already, which is
    /// so after a command before it.
    void start();

    /// What comes now builds the project `name`. For when a build has more than one.
    void setProject(const wxString& name) { m_project = name; }

    /// Show in the status bar what is done now.
    void showProgress(const wxString& text) const;

    /// Something was compiled, or a program or library was made.
    void addCompiled() { m_compiled++; }
    void addOutput() { m_hasOutput = true; }

    /// Whether everything was there already.
    [[nodiscard]] auto isUpToDate() const -> bool { return m_compiled == 0 && !m_hasOutput; }

    /// Show messages that belong together. Jumps to the first error of the build, unless
    /// `mayJump` is false, or the user did something in the editor since `start`.
    void addMessages(std::vector<FbcMessage> messages, bool mayJump = true);

    /// Log what built it: the versions of FBIde, of the compiler of `config`, and of the system.
    void addSystemInfo(const ResolvedCompilerConfig& config) const;

    /// `title`, what was counted, and the time since `start`, such as
    /// `Build failed: 2 errors, 1 warning (1.4 s)`. The number of files only `withFiles`.
    [[nodiscard]] auto summary(const wxString& title, bool withFiles = false) const -> wxString;

private:
    /// Where the user is.
    struct Place final {
        const Document* document = nullptr; ///< Never dereferenced later.
        int caret = 0;
        bool modified = false;

        auto operator==(const Place&) const -> bool = default;
    };
    [[nodiscard]] auto currentPlace() const -> Place;

    /// The path of a file in a message as the user sees it, relative if possible.
    [[nodiscard]] auto shownPath(const std::filesystem::path& file) const -> wxString;

    Context* m_ctx; ///< Never null. A pointer, as a report is assigned.
    /// The root of the project, or the folder of the standalone file. That one may have no folder.
    std::filesystem::path m_folder;
    bool m_isStandalone;
    bool m_started = false;
    std::chrono::steady_clock::time_point m_start {};
    Place m_place {}; ///< At the start.
    bool m_jumped = false;
    wxString m_project; ///< Empty when there is only one.
    std::size_t m_compiled = 0;
    bool m_hasOutput = false;
    std::size_t m_errors = 0;
    std::size_t m_warnings = 0;
};

} // namespace fbide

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
#include "ui/CompilerLog.hpp"

namespace fbide {
class BuildView;
class Context;
class Document;
class Project;
class ProjectBase;
struct ResolvedCompilerConfig;

/// Seconds since `start` with one decimal, for the user.
[[nodiscard]] auto describeTime(std::chrono::steady_clock::time_point start) -> wxString;

/// The messages in `lines`, which a compiler wrote that ran in `directory`. Those about a
/// file that isn't there have the whole line as text. Leaves out empty lines. Knows those of
/// resource compilers, too.
///
/// fbc uses gcc and the assembler for files that it makes and deletes. Errors in these are about `source`,
/// if that is known. Warnings are left out, as they are about C code that the user hasn't written, and so is
/// what only explains a message.
[[nodiscard]] auto readMessages(
    const wxArrayString& lines, const std::filesystem::path& directory, const std::filesystem::path& source = {}
) -> std::vector<FbcMessage>;

/// Shows the user how one build goes, also of several projects: its messages in the output list, what was run
/// in the log, and in the status bar what is done now, how far it is, and the outcome.
class BuildReport final {
public:
    /// For a build of the open `project`, or of the standalone file `source` in it.
    BuildReport(Context& ctx, const ProjectBase& project, const Document* source);

    /// Empty the output list and the log, and write to that what is built, or only `file` of it. Does nothing
    /// when the build has started already, which is so after a command before it. `title` is the key of the text
    /// that says what is done.
    void start(const wxString& file = {}, const char* title = "commands.compile.name");

    /// What comes now builds `project`, the one at `index` of `count`. For when a build has more than one.
    void setProject(const Project& project, std::size_t index, std::size_t count);

    /// Show in the status bar what is done now.
    void showProgress(const wxString& text) const;

    /// Show there how much of the project is done, from 0 to 1. Until it is known, the bar only shows that something is.
    void setShare(double share) const;

    /// Something was compiled, or a program or library was made.
    void addCompiled() { m_compiled++; }
    void addOutput() { m_hasOutput = true; }

    /// Whether everything was there already.
    [[nodiscard]] auto isUpToDate() const -> bool { return m_compiled == 0 && !m_hasOutput; }

    /// Show messages that belong together. Jumps to the first error of the build, unless
    /// `mayJump` is false, or the user did something in the editor since `start`.
    void addMessages(std::vector<FbcMessage> messages, bool mayJump = true);

    /// Show an error that isn't from the compiler, also in the log.
    void addProblem(const wxString& text);

    /// A call of the compiler that has ended.
    struct Step final {
        wxString title;
        wxString reason; ///< Why it was needed. May be empty.
        wxString command;
        wxArrayString output;
        std::filesystem::path directory; ///< In which it ran.
        wxString time;
        bool success;
    };
    void logStep(const Step& step) const;

    /// Log something less important.
    void logDetail(const wxString& text) const;

    /// Log how the build ended: `text`, usually that of the status bar. Before it come the `output`, unless that is empty,
    /// and the versions of FBIde, of the compiler of `config`, and of the system.
    void logEnd(const wxString& text, CompilerLog::Style style, const ResolvedCompilerConfig& config, const std::filesystem::path& output = {}) const;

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

    [[nodiscard]] auto view() const -> BuildView&;

    /// The path of a file in a message as the user sees it, relative if possible.
    [[nodiscard]] auto shownPath(const std::filesystem::path& file) const -> wxString;

    Context* m_ctx; ///< Never null. A pointer, as a report is assigned.
    /// The root of the project, or the folder of the standalone file. That one may have no folder.
    std::filesystem::path m_folder;
    bool m_isStandalone;
    wxString m_title; ///< What is built.
    bool m_started = false;
    std::chrono::steady_clock::time_point m_start {};
    Place m_place {}; ///< At the start.
    bool m_jumped = false;
    wxString m_project; ///< Empty when there is only one.
    std::size_t m_index = 0;
    std::size_t m_count = 1; ///< Number of projects.
    std::size_t m_compiled = 0;
    bool m_hasOutput = false;
    std::size_t m_errors = 0;
    std::size_t m_warnings = 0;
};

} // namespace fbide

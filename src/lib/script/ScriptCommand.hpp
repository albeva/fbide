//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "document/TextEncoding.hpp"
#include "script/Script.hpp"

namespace fbide {
class Context;

/// Headless `fbide script <file>` command: checks a script and runs it. The
/// script has the whole library, and writes to stdout.
class ScriptCommand final {
public:
    NO_COPY_AND_MOVE(ScriptCommand)

    struct Options {
        bool checkOnly = false;  ///< `--check`: report errors, run nothing.
        wxString file;           ///< As given, which is how messages name it.
        wxArrayString arguments; ///< For the script, which reads them with `Command`.
    };

    ScriptCommand(Context& ctx, Options options);

    /// Returns the exit code of the process: that of the script, or
    /// `EXIT_FAILURE` after an error, which is reported on stderr.
    [[nodiscard]] auto run() const -> int;

    /// `<file>(<line>,<column>): error: <message>`
    [[nodiscard]] static auto describe(const std::string& file, const script::Diagnostic& diagnostic) -> std::string;
    /// The same, followed by the active procedures when there are any.
    [[nodiscard]] static auto describe(const std::string& file, const script::RunError& error) -> std::string;

private:
    [[nodiscard]] auto makeEnvironment() const -> std::shared_ptr<const script::Environment>;
    /// The editor's fallback for files that aren't UTF-8 (`editor.encoding`).
    [[nodiscard]] auto defaultEncoding() const -> TextEncoding;

    Context& m_ctx;
    Options m_options;
};

} // namespace fbide

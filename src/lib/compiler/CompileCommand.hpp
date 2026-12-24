//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"

namespace fbide {
class ConfigManager;
struct ResolvedCompilerConfig;

/// Builds a command line for the FreeBASIC compiler (fbc).
///
/// Replaces meta-tags in the config template:
/// - `<$fbc>`  — compiler executable path
/// - `<$file>` — source file path, or all the arguments for building a project
class CompileCommand final {
public:
    /// Set the source file to compile.
    void setSourceFile(const wxString& path) { m_sourceFile = path; }

    /// Build the command line for a resolved configuration. The
    /// compiler path inside `cfg` is resolved against the IDE's
    /// app directory before substitution.
    [[nodiscard]] auto build(const ResolvedCompilerConfig& cfg, const ConfigManager& cm) const -> wxString;

    /// Build the command line from explicit template and compiler path.
    [[nodiscard]] auto build(const wxString& compileTemplate, const wxString& compiler) const -> wxString;

    /// Create a command for the given source file.
    [[nodiscard]] static auto makeDefault(const wxString& sourceFile) -> CompileCommand;

    /// Create a command for building a project. The `arguments` name the output,
    /// the files, and so on. They take the place of `<$file>` and of quotes around
    /// it, and get quotes of their own where they need them.
    [[nodiscard]] static auto makeProject(std::vector<wxString> arguments) -> CompileCommand;

    /// The first argument of a project that doesn't reach fbc as it is, or an empty
    /// text. On Windows it gets its command line in the code page of the system,
    /// which doesn't have all characters.
    [[nodiscard]] auto findUnreadable() const -> wxString;

    /// Extract the directories passed to fbc via `-i <path>` in a compile
    /// command template, in order. Mirrors fbc's syntax: `-i` is a
    /// standalone argument followed by the path, which may be double-quoted
    /// to embrace spaces. Meta-tags (`<$fbc>` etc.) and other flags are
    /// ignored — only literal `-i` paths come back. Lets `#include`
    /// navigation search the same directories the compiler does.
    [[nodiscard]] static auto extractIncludePaths(const wxString& compileTemplate) -> std::vector<std::filesystem::path>;

    /// Extract the symbol names defined via fbc's `-d <name>[=<value>]` in a
    /// compile command template, in order, lowercased. Like `-i`, `-d` is a
    /// standalone argument followed by the definition; any `=value` suffix is
    /// dropped. Lowercased to match the case-insensitive intellisense
    /// preprocessor evaluator (`#ifdef` / `#if defined()`).
    [[nodiscard]] static auto extractDefines(const wxString& compileTemplate) -> std::vector<std::string>;

    /// `-i` include directories and (lowercased) `-d` define names from one
    /// template, in a single tokenisation pass — for the intellisense config
    /// refresh, which needs both.
    struct IncludesAndDefines {
        std::vector<std::filesystem::path> includePaths;
        std::vector<std::string> defines;
    };
    [[nodiscard]] static auto extractIncludesAndDefines(const wxString& compileTemplate) -> IncludesAndDefines;

    /// Split a compile-command template into shell-style tokens, honouring
    /// double quotes (which are stripped); whitespace outside quotes separates.
    /// Two double quotes inside quotes stand for one that is part of the token.
    [[nodiscard]] static auto tokenizeTemplate(const wxString& compileTemplate) -> std::vector<wxString>;

    /// The reverse of `tokenizeTemplate`: quotes the tokens that need it.
    [[nodiscard]] static auto joinTokens(const std::vector<wxString>& tokens) -> wxString;

private:
    wxString m_sourceFile;             ///< Source file to compile.
    std::vector<wxString> m_arguments; ///< For building a project, instead of a source file.
};

} // namespace fbide

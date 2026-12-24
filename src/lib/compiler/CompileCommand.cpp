//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "CompileCommand.hpp"
#include "CompilerConfigCatalog.hpp"
#include "QuoteUtils.hpp"
#include "config/ConfigManager.hpp"
#include "utils/PathConversions.hpp"
using namespace fbide;

namespace {
// Quotes also what only means something to a shell: a template may start one.
auto quoteIfNeeded(const wxString& argument) -> wxString {
#ifdef __WXMSW__
    constexpr std::string_view plainChars = "-_./:=\\";
#else
    constexpr std::string_view plainChars = "-_./:=";
#endif
    const bool plain = !argument.empty() && std::ranges::all_of(argument.utf8_string(), [&](const char ch) {
        return std::isalnum(static_cast<unsigned char>(ch)) != 0 || plainChars.contains(ch);
    });
    if (plain) {
        return argument;
    }
    wxString quoted = "\"";
    std::size_t backslashes = 0; // right before the current character
    for (const auto ch : argument) {
        if (ch == '\\') {
            backslashes++;
#ifndef __WXMSW__
            quoted += '\\';
#endif
        } else {
            if (ch == '"') {
#ifdef __WXMSW__
                quoted.append(backslashes, '\\'); // they only need it in front of a quote
#endif
                quoted += '\\';
            }
            backslashes = 0;
        }
        quoted += ch;
    }
#ifdef __WXMSW__
    quoted.append(backslashes, '\\');
#endif
    return quoted + "\"";
}
} // namespace

auto CompileCommand::build(const ResolvedCompilerConfig& cfg, const ConfigManager& cm) const -> wxString {
    wxFileName path { toWxString(cfg.path) };
    path.MakeAbsolute(toWxString(cm.getAppDir()));
    return build(cfg.compileCommand, path.GetFullPath());
}

auto CompileCommand::build(const wxString& compileTemplate, const wxString& compiler) const -> wxString {
    auto cmd = compileTemplate;

    cmd.Replace("<$fbc>", escapeQuotes(compiler));
    if (m_arguments.empty()) {
        cmd.Replace("<$file>", escapeQuotes(m_sourceFile));
    } else {
        wxString arguments;
        for (const auto& argument : m_arguments) {
            arguments += (arguments.empty() ? "" : " ") + quoteIfNeeded(argument);
        }
        cmd.Replace("\"<$file>\"", arguments);
        cmd.Replace("<$file>", arguments);
    }

    return cmd.Strip(wxString::both);
}

auto CompileCommand::makeDefault(const wxString& sourceFile) -> CompileCommand {
    CompileCommand cmd;
    cmd.setSourceFile(sourceFile);
    return cmd;
}

auto CompileCommand::makeProject(std::vector<wxString> arguments) -> CompileCommand {
    CompileCommand cmd;
    cmd.m_arguments = std::move(arguments);
    return cmd;
}

auto CompileCommand::findUnreadable() const -> wxString {
#ifdef __WXMSW__
    for (const auto& argument : m_arguments) {
        if (wxConvLocal.FromWChar(nullptr, 0, argument.wc_str()) == wxCONV_FAILED) {
            return argument;
        }
    }
#endif
    return {};
}

auto CompileCommand::tokenizeTemplate(const wxString& compileTemplate) -> std::vector<wxString> {
    // Respect double quotes (stripped from the resulting tokens); whitespace
    // outside quotes separates tokens — the way a shell, and fbc's own argument
    // parsing, see it.
    std::vector<wxString> tokens;
    wxString current;
    bool inQuotes = false;
    bool hasToken = false;
    const auto flush = [&] {
        if (hasToken) {
            tokens.push_back(current);
            current.clear();
            hasToken = false;
        }
    };
    for (auto it = compileTemplate.begin(); it != compileTemplate.end(); ++it) {
        const auto ch = *it;
        if (ch == '"') {
            if (const auto next = std::next(it); inQuotes && next != compileTemplate.end() && *next == '"') {
                current += ch;
                it = next;
                continue;
            }
            inQuotes = !inQuotes;
            hasToken = true; // an opening quote begins a token, even if empty
        } else if (!inQuotes && (ch == ' ' || ch == '\t')) {
            flush();
        } else {
            current += ch;
            hasToken = true;
        }
    }
    flush();
    return tokens;
}

auto CompileCommand::joinTokens(const std::vector<wxString>& tokens) -> wxString {
    wxString text;
    for (auto token : tokens) {
        if (token.empty() || token.find_first_of(" \t\"") != wxString::npos) {
            token.Replace("\"", "\"\"");
            token = "\"" + token + "\"";
        }
        text += text.empty() ? token : " " + token;
    }
    return text;
}

namespace {
// fbc takes the include directory as the argument *after* a standalone `-i`
// (the glued `-i<path>` form is not valid fbc, so it isn't parsed); a trailing
// `-i` with no following token is ignored.
auto includePathsFromTokens(const std::vector<wxString>& tokens) -> std::vector<std::filesystem::path> {
    std::vector<std::filesystem::path> paths;
    for (std::size_t i = 0; i + 1 < tokens.size(); ++i) {
        if (tokens[i] == "-i" && !tokens[i + 1].empty()) {
            paths.push_back(toFsPath(tokens[i + 1]));
            ++i; // consume the path token
        }
    }
    return paths;
}

// Like `-i`, fbc takes the definition as the argument *after* a standalone `-d`.
// The definition is `name` or `name=value`; only the (lowercased) name is
// relevant to `#ifdef`/`defined()`, so any `=value` suffix is dropped.
auto definesFromTokens(const std::vector<wxString>& tokens) -> std::vector<std::string> {
    std::vector<std::string> defines;
    for (std::size_t i = 0; i + 1 < tokens.size(); ++i) {
        if (tokens[i] == "-d" && !tokens[i + 1].empty()) {
            if (const wxString name = tokens[i + 1].BeforeFirst('='); !name.empty()) {
                defines.push_back(name.Lower().utf8_string());
            }
            ++i; // consume the definition token
        }
    }
    return defines;
}
} // namespace

auto CompileCommand::extractIncludesAndDefines(const wxString& compileTemplate, const std::vector<wxString>& arguments) -> IncludesAndDefines {
    auto tokens = tokenizeTemplate(compileTemplate);
    if (const auto file = std::ranges::find(tokens, wxString("<$file>")); file != tokens.end()) {
        tokens.insert(tokens.erase(file), arguments.begin(), arguments.end());
    }
    return { .includePaths = includePathsFromTokens(tokens), .defines = definesFromTokens(tokens) };
}

auto CompileCommand::extractTargetFlags(const wxString& compileTemplate) -> std::vector<wxString> {
    const auto tokens = tokenizeTemplate(compileTemplate);
    std::vector<wxString> flags;
    for (std::size_t i = 0; i + 1 < tokens.size(); ++i) {
        if (tokens[i] == "-target" || tokens[i] == "-arch") {
            flags.push_back(tokens[i]);
            flags.push_back(tokens[++i]);
        }
    }
    return flags;
}

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "MakeCommand.hpp"
#include "CompileCommand.hpp"
#include "CompilerConfigCatalog.hpp"
#include "config/ConfigManager.hpp"
using namespace fbide;
namespace fs = std::filesystem;

namespace {
#ifdef __WXMSW__
constexpr auto kExtension = ".exe";
#else
constexpr auto kExtension = "";
#endif

auto searchPath(const wxString& name) -> fs::path {
    wxPathList folders;
    folders.AddEnvList("PATH");
    const auto file = wxFileName(name).HasExt() ? name : name + kExtension;
    const auto found = folders.FindAbsoluteValidPath(file);
    return !found.empty() && wxIsExecutable(found) ? toFsPath(found) : fs::path {};
}

/// `argument` with the path of the compiler for `<$fbc>`. Make gives the value to a shell, which may take a
/// backslash for something else, and a space for the end. So the path has slashes, and quotes when it needs them.
auto insertCompiler(wxString argument, const fs::path& compiler) -> wxString {
    auto path = wxString::FromUTF8(toUtf8(compiler)); // with slashes
    const auto quoted = "\"" + path + "\"";
    argument.Replace("\"<$fbc>\"", quoted);
    argument.Replace("<$fbc>", path.Contains(" ") ? quoted : path);
    return argument;
}
} // namespace

auto fbide::findMake(ConfigManager& config) -> fs::path {
    const wxString chosen = config.config().get_or(kMakeProgramKey, "");
    if (!chosen.empty()) {
        if (chosen.find_first_of("/\\") == wxString::npos) {
            return searchPath(chosen);
        }
        const auto path = (config.getAppDir() / toFsPath(chosen)).lexically_normal();
        return wxIsExecutable(toWxString(path)) ? path : fs::path {};
    }
    for (const auto* name : { "make", "mingw32-make", "gmake" }) {
        if (auto found = searchPath(name); !found.empty()) {
            return found;
        }
    }
    return {};
}

auto MakeCommand::forProject(
    const Project& project, const FbcSystem& system, const ConfigManager& config, fs::path program, const Purpose purpose
) -> MakeCommand {
    const auto settings = project.getTargetSettings(system);
    MakeCommand command { .program = std::move(program) };
    auto& arguments = command.arguments;
    if (!settings.makefile.empty()) {
        arguments.insert(arguments.end(), { "-f", settings.makefile });
    }
    const auto compiler = (config.getAppDir() / project.getCompilerConfig(nullptr).path).lexically_normal();
    for (const auto& argument : settings.makeArguments) {
        arguments.push_back(insertCompiler(argument, compiler));
    }
    if (purpose == Purpose::Run && !project.getParameters().empty()) {
        arguments.push_back("ARGS=" + project.getParameters()); // as many makefiles call it
    }
    const auto rules = [&]() -> wxString {
        switch (purpose) {
        case Purpose::Build:
            return settings.makeBuild;
        case Purpose::Run:
            return settings.makeRun;
        case Purpose::Clean:
            return settings.makeClean.empty() ? wxString(kDefaultCleanRule) : settings.makeClean;
        }
        return {};
    }();
    std::ranges::move(CompileCommand::tokenizeTemplate(rules), std::back_inserter(arguments));
    return command;
}

auto MakeCommand::toShell() const -> wxString {
#ifdef __WXMSW__
    return "\"" + toWxString(program) + "\" " + toParameters();
#else
    // Nothing means anything to the shell between single quotes, but there can't be one in them.
    const auto quote = [](wxString text) {
        text.Replace("'", "'\\''");
        return "'" + text + "'";
    };
    auto text = quote(toWxString(program));
    for (const auto& argument : arguments) {
        text += " " + quote(argument);
    }
    return text;
#endif
}

auto MakeCommand::toParameters() const -> wxString {
    wxString text;
    for (const auto& argument : arguments) {
        text += (text.empty() ? "" : " ") + CompileCommand::quoteArgument(argument);
    }
    return text;
}

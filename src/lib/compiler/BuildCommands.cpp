//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "BuildCommands.hpp"
#include "CompilerConfigCatalog.hpp"
#include "config/ConfigManager.hpp"
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

using namespace fbide;
namespace fs = std::filesystem;

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------

auto BuildCommands::forProject(const Project& project, const FbcSystem& system, const ConfigManager& config) -> BuildCommands {
    auto settings = project.getTargetSettings(system);
    const auto* target = project.getTarget();
    const auto native = [](const fs::path& path) { return toWxString(path.lexically_normal().make_preferred()); };
    const auto& root = project.getRoot()->path;
    return {
        .before = std::move(settings.before),
        .after = std::move(settings.after),
        .directory = root,
        .variables = {
            { "FBIDE_PROJECT_DIR", native(root) },
            { "FBIDE_OUTPUT", native(project.getOutputPath(system)) },
            { "FBIDE_TARGET", target != nullptr ? target->name : wxString(kDefaultTargetName) },
            { "FBIDE_SYSTEM", system.name },
            { "FBIDE_FBC", native(config.getAppDir() / project.getCompilerConfig(nullptr).path) },
        },
    };
}

// ---------------------------------------------------------------------------
// Shell
// ---------------------------------------------------------------------------

auto fbide::makeShellCall(const wxString& command, const std::vector<BuildCommands::Variable>& variables) -> ShellCall {
    ShellCall call;
    wxGetEnvMap(&call.environment);
    const auto set = [&](const wxString& name, const wxString& value) {
#ifdef __WXMSW__
        // Here the case of a name doesn't count, and it must not be there twice.
        std::erase_if(call.environment, [&](const auto& entry) { return entry.first.IsSameAs(name, false); });
#endif
        call.environment[name] = value;
    };
    for (const auto& [name, value] : variables) {
        set(name, value);
    }

#ifdef __WXMSW__
    // By its full path, as the project may have a cmd.exe of its own.
    std::array<wchar_t, MAX_PATH> folder {};
    ::GetSystemDirectoryW(folder.data(), static_cast<UINT>(folder.size()));
    const auto cmd = "\"" + wxString(folder.data()) + "\\cmd.exe\"";

    // /D: without the AutoRun commands of the user. /S: only the outer quotes go. The command runs in
    // the second cmd. The first one only joins the two streams, for which wxWidgets makes a pipe each.
    // It gets the command as a variable with "!", whose value it takes as it is, whatever is in there.
    set("FBIDE_COMMAND", command);
    call.commandLine = cmd + " /D /V:ON /S /C \"2>&1 " + cmd + " /D /S /C \"!FBIDE_COMMAND!\"\"";
#else
    // wxWidgets splits this into arguments. It takes a backslash as in a shell.
    auto quoted = command;
    quoted.Replace("\\", "\\\\");
    quoted.Replace("\"", "\\\"");
    call.commandLine = "/bin/sh -c \"exec 2>&1\n" + quoted + "\"";
#endif
    return call;
}

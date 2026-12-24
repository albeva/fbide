//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "BuildCommands.hpp"
#include <wx/sstream.h>
#include "CompilerConfigCatalog.hpp"
#include "config/ConfigManager.hpp"
#include "document/DocumentPath.hpp"
#include "workspace/ProjectFile.hpp"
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

auto BuildCommands::variablesFor(const wxString& command) const -> std::vector<Variable> {
    std::vector<Variable> used;
    std::ranges::copy_if(variables, std::back_inserter(used), [text = command.Upper()](const Variable& variable) {
#ifdef __WXMSW__
        if (std::ranges::any_of(variable.second, [](const wxUniChar ch) { return ch < 0x20 || wxString("&|<>^\"%!").find(ch) != wxString::npos; })) {
            return true;
        }
#endif
        return text.Contains(variable.first);
    });
    return used;
}

auto BuildCommands::textsToAgree() const -> std::vector<wxString> {
    std::vector<wxString> texts;
    for (const auto& command : { before, after }) {
        if (command.empty()) {
            continue;
        }
        auto& text = texts.emplace_back(command);
        for (const auto& [name, value] : variablesFor(command)) {
            text += "\n" + name + "=" + value;
        }
    }
    return texts;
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

auto fbide::showHidden(const wxString& text) -> wxString {
    constexpr std::size_t kManySpaces = 4;
    // Those that change the direction of the text, have no width, or are other kinds of a space. The
    // functions of the system for this differ too much. All above U+FFFF, as there are many of them
    // there. On Windows these are two characters from D800 to DFFF.
    const auto isHidden = [](const wxUniChar ch) {
        const auto code = ch.GetValue();
        const auto between = [code](const wxUint32 first, const wxUint32 last) { return code >= first && code <= last; };
        return code < 0x20 || between(0x7F, 0xA0) || code == 0xAD || code == 0x034F || code == 0x061C || between(0x115F, 0x1160)
            || between(0x17B4, 0x17B5) || between(0x180B, 0x180E) || between(0x2000, 0x200F) || between(0x2028, 0x202F)
            || between(0x205F, 0x206F) || code == 0x2800 || code == 0x3000 || code == 0x3164 || between(0xFE00, 0xFE0F)
            || code == 0xFEFF || code == 0xFFA0 || between(0xFFF9, 0xFFFB) || between(0xD800, 0xDFFF) || code > 0xFFFF;
    };
    wxString result;
    std::size_t spaces = 0;
    const auto addSpaces = [&] {
        result += spaces < kManySpaces ? wxString(' ', spaces) : wxString::Format("<%zu spaces>", spaces);
        spaces = 0;
    };
    for (const auto ch : text) {
        if (ch == ' ') {
            spaces++;
            continue;
        }
        addSpaces();
        if (isHidden(ch)) {
            result += wxString::Format("<U+%04X>", ch.GetValue());
        } else {
            result += ch;
        }
    }
    addSpaces();
    return result;
}

// ---------------------------------------------------------------------------
// Agreed commands
// ---------------------------------------------------------------------------

namespace {
/// A project file as `pathKey`, and what the user has agreed to for it.
struct Agreement final {
    wxString project;
    std::vector<wxString> texts;
};

/// The keys and sections of the file have only a number, as a path or a command can't be one.
auto numbered(const char* name, const std::size_t number) -> wxString {
    return name + std::to_string(number);
}

auto loadAgreements(const fs::path& store) -> std::vector<Agreement> {
    const wxLogNull quiet; // there is no file before the first command
    const auto text = ProjectFile::readText(store);
    if (!text) {
        return {};
    }
    wxStringInputStream in(*text);
    wxFileConfig cfg(in, wxConvUTF8);
    cfg.SetExpandEnvVars(false); // a command has to stay as it is
    std::vector<Agreement> agreements;
    wxString value;
    for (std::size_t section = 1; cfg.Read("/" + numbered("project", section) + "/file", &value); section++) {
        auto& agreement = agreements.emplace_back(value);
        for (std::size_t key = 1; cfg.Read("/" + numbered("project", section) + "/" + numbered("command", key), &value); key++) {
            agreement.texts.push_back(value);
        }
    }
    return agreements;
}
} // namespace

auto fbide::isAgreed(const fs::path& store, const fs::path& project, const std::vector<wxString>& texts) -> bool {
    const auto agreements = loadAgreements(store);
    const auto it = std::ranges::find(agreements, pathKey(project), &Agreement::project);
    return it != agreements.end() && std::ranges::all_of(texts, [&](const wxString& text) {
        return std::ranges::find(it->texts, text) != it->texts.end();
    });
}

void fbide::rememberAgreed(const fs::path& store, const fs::path& project, const std::vector<wxString>& texts) {
    const wxLogNull quiet;
    auto agreements = loadAgreements(store); // another FBIde may have added something
    const auto key = pathKey(project);
    auto it = std::ranges::find(agreements, key, &Agreement::project);
    if (it == agreements.end()) {
        it = agreements.insert(it, Agreement { .project = key, .texts = {} });
    }
    for (const auto& text : texts) {
        if (std::ranges::find(it->texts, text) == it->texts.end()) {
            it->texts.push_back(text);
        }
    }

    wxFileConfig cfg(wxEmptyString, wxEmptyString, wxEmptyString, wxEmptyString, 0);
    for (std::size_t section = 0; section < agreements.size(); section++) {
        const auto group = "/" + numbered("project", section + 1) + "/";
        cfg.Write(group + "file", agreements[section].project);
        for (std::size_t index = 0; index < agreements[section].texts.size(); index++) {
            cfg.Write(group + numbered("command", index + 1), agreements[section].texts[index]);
        }
    }
    wxString text;
    wxStringOutputStream out(&text, wxConvUTF8);
    cfg.Save(out, wxConvUTF8);
    std::ignore = ProjectFile::write(store, text);
}

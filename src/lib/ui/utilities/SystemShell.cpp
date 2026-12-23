//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "SystemShell.hpp"
#include "utils/PathConversions.hpp"

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#include <shellapi.h>
#include <shlobj.h>
#endif

using namespace fbide;

namespace {
/// Quote a path for a shell command line.
auto quoted(const wxString& path) -> wxString {
    return "\"" + path + "\"";
}
} // namespace

void SystemShell::revealInFileManager(const wxString& path) {
#ifdef __WXMSW__
    // `explorer /select,<path>` opens the parent folder with the item selected.
    wxExecute("explorer /select," + quoted(path), wxEXEC_ASYNC);
#elif defined(__WXMAC__)
    // `open -R` reveals (selects) the item in Finder.
    wxExecute("open -R " + quoted(path), wxEXEC_ASYNC);
#else
    // No portable "select"; open the containing directory.
    const wxString dir = wxFileName(path).GetPath();
    wxExecute("xdg-open " + quoted(dir), wxEXEC_ASYNC);
#endif
}

void SystemShell::showProperties(const wxString& path) {
#ifdef __WXMSW__
    SHObjectProperties(nullptr, SHOP_FILEPATH, path.wc_str(), nullptr);
#else
    (void) path;
#endif
}

auto SystemShell::propertiesSupported() -> bool {
#ifdef __WXMSW__
    return true;
#else
    return false;
#endif
}

void SystemShell::openTerminal(const wxString& dir, const wxString& terminalCommand) {
#ifdef __WXMAC__
    // `open -a Terminal` re-launches Terminal through LaunchServices, which
    // ignores an inherited working directory. Pass the folder as an argument
    // instead — `open` hands it to Terminal, which opens a new window there.
    const auto command = dir.IsEmpty() ? terminalCommand : terminalCommand + " " + quoted(dir);
    wxExecute(command, wxEXEC_ASYNC);
#else
    // Launch the configured terminal with its working directory set to the folder.
    wxExecuteEnv env;
    env.cwd = dir;
    wxExecute(terminalCommand, wxEXEC_ASYNC, nullptr, &env);
#endif
}

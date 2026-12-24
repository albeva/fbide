//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "FileActions.hpp"
#include "SideBarManager.hpp"
#include "app/Context.hpp"
#include "compiler/AsyncProcess.hpp"
#include "config/ConfigManager.hpp"
#include "document/Document.hpp"
#include "document/DocumentManager.hpp"
#include "document/DocumentType.hpp"
#include "format/QuickFormat.hpp"
#include "ui/utilities/SystemShell.hpp"
#include "utils/PathConversions.hpp"
#include "utils/PlatformTrash.hpp"
#include "workspace/WorkspaceManager.hpp"
using namespace fbide;

namespace {
// True when `path` is a file the OS can execute directly: by extension on
// Windows, by the execute permission bit elsewhere. Directories (including macOS
// .app bundles) are excluded — they go to the default handler.
auto isExecutableFile(const wxString& path) -> bool {
    const auto fsPath = toFsPath(path);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(fsPath, ec)) {
        return false;
    }
#ifdef __WXMSW__
    const auto ext = wxFileName(path).GetExt().Lower();
    return ext == "exe" || ext == "com" || ext == "bat" || ext == "cmd";
#else
    constexpr auto execBits = std::filesystem::perms::owner_exec
                            | std::filesystem::perms::group_exec | std::filesystem::perms::others_exec;
    return (std::filesystem::status(fsPath, ec).permissions() & execBits) != std::filesystem::perms::none;
#endif
}

// Run an executable detached, with its working directory set to its own folder
// so it resolves relative paths against where it lives. Fire-and-forget: fbide
// neither captures its output nor tracks its lifetime.
void launchExecutable(const wxString& path) {
    const auto folder = toWxString(toFsPath(path).parent_path());
    if (auto* proc = AsyncProcess::exec("\"" + path + "\"", folder, false, [](ProcessResult) {}); proc != nullptr) {
        proc->detach();
    }
}

void copyToClipboard(const wxString& text) {
    if (wxTheClipboard->Open()) {
        wxTheClipboard->SetData(make_unowned<wxTextDataObject>(text));
        wxTheClipboard->Close();
    }
}
} // namespace

FileActions::FileActions(Context& ctx, wxWindow* window)
: m_ctx(ctx)
, m_window(window) {}

// ---------------------------------------------------------------------------
// Menu
// ---------------------------------------------------------------------------

void FileActions::appendOpenItems(wxMenu& menu, const wxString& path) const {
    menu.Append(Open, text("open", "Open"));
    // Supported types already open in fbide via the default action; for the
    // rest, offer an explicit override next to the OS-default Open.
    if (!isSupportedFile(path)) {
        menu.Append(OpenInFbide, text("openInFbide", "Open in FBIde"));
    }
    // Reformat is offered only for FreeBASIC source files.
    if (m_ctx.getConfigManager().documentTypeForPath(toFsPath(path)) == DocumentType::FreeBASIC) {
        menu.Append(Reformat, text("reformat", "Reformat"));
    }
}

void FileActions::appendTerminalItem(wxMenu& menu) const {
    menu.Append(Terminal, text("openTerminal", "Open Terminal Here"));
}

void FileActions::appendPathItems(wxMenu& menu, const bool showInBrowser) const {
    auto copyMenu = std::make_unique<wxMenu>();
    copyMenu->Append(CopyWindowsPath, text("pathWindows", "Windows Path"));
    copyMenu->Append(CopyUnixPath, text("pathUnix", "Unix Path"));
    copyMenu->AppendSeparator();
    copyMenu->Append(CopyName, text("copyName", "Copy Name"));
    menu.AppendSubMenu(copyMenu.release(), text("copyPath", "Copy Path"));
    if (showInBrowser) {
        menu.Append(ShowInBrowser, m_ctx.tr("tabContext.showInBrowser"));
    }
    menu.Append(Reveal, revealLabel());
}

void FileActions::appendPropertiesItem(wxMenu& menu) const {
    if (SystemShell::propertiesSupported()) {
        menu.Append(Properties, text("properties", "Properties"));
    }
}

auto FileActions::run(const int id, const wxString& path) const -> bool {
    switch (id) {
    case Open:
        open(path);
        return true;
    case OpenInFbide:
        m_ctx.getWorkspaceManager().openFile(toFsPath(path));
        return true;
    case Reformat: {
        // Open (or activate) the file, then reformat its editor in place.
        auto* doc = m_ctx.getWorkspaceManager().openFile(toFsPath(path));
        if (doc != nullptr && doc->getEditor() != nullptr) {
            QuickFormat(m_ctx).run(*doc->getEditor());
        }
        return true;
    }
    case Terminal:
        SystemShell::openTerminal(path, ConfigManager::getTerminal());
        return true;
    case CopyWindowsPath: {
        wxString win = path;
        win.Replace("/", "\\");
        copyToClipboard(win);
        return true;
    }
    case CopyUnixPath: {
        wxString unixPath = path;
        unixPath.Replace("\\", "/");
        copyToClipboard(unixPath);
        return true;
    }
    case CopyName:
        copyToClipboard(wxFileName(path).GetFullName());
        return true;
    case ShowInBrowser:
        m_ctx.getSideBarManager().locateFile(path);
        return true;
    case Reveal:
        SystemShell::revealInFileManager(path);
        return true;
    case Properties:
        SystemShell::showProperties(path);
        return true;
    default:
        return false;
    }
}

// ---------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------

void FileActions::open(const wxString& path) const {
    if (isSupportedFile(path)) {
        m_ctx.getWorkspaceManager().openFile(toFsPath(path));
    } else if (isExecutableFile(path)) {
        launchExecutable(path);
    } else {
        wxLaunchDefaultApplication(path); // hand off to the OS default app
    }
}

auto FileActions::rename(const wxString& path, const wxString& newName) const -> wxString {
    const auto source = toFsPath(path);
    const wxString oldName = toWxString(source.filename());
    if (!checkName(newName, toWxString(source.parent_path()), path)) {
        return {};
    }
    std::error_code ec;
    if (!std::filesystem::is_directory(source, ec)) {
        const wxString oldExt = wxFileName(oldName).GetExt();
        const wxString newExt = wxFileName(newName).GetExt();
        if (!oldExt.IsSameAs(newExt, false)) {
            const wxString msg = wxString::Format(
                text("extChangeConfirm", R"(Change the extension from "%s" to "%s"?)"), oldExt, newExt
            );
            if (wxMessageBox(msg, text("extChangeTitle", "Change Extension?"), wxYES_NO | wxICON_QUESTION, m_window) != wxYES) {
                return {};
            }
        }
    }
    if (!m_ctx.getWorkspaceManager().renamePath(source, newName)) {
        showError("renameFailed", R"(Could not rename "%s".)", oldName);
        return {};
    }
    return toWxString(source.parent_path() / toFsPath(newName));
}

auto FileActions::remove(const wxString& path) const -> bool {
    const auto target = toFsPath(path);
    return m_ctx.getWorkspaceManager().deletePath(target, [&] {
        std::error_code ec;
        if (std::filesystem::symlink_status(target, ec).type() == std::filesystem::file_type::not_found || moveToTrash(target)) {
            return true;
        }
        const wxString name = toWxString(target.filename());
        const wxString msg = wxString::Format(
            text("deletePermanentConfirm", R"(Could not move "%s" to the Recycle Bin. Delete it permanently? This cannot be undone.)"), name
        );
        if (wxMessageBox(msg, text("deletePermanentTitle", "Delete Permanently"), wxYES_NO | wxNO_DEFAULT | wxICON_WARNING, m_window) != wxYES) {
            return false;
        }
        std::filesystem::remove_all(target, ec);
        if (ec) {
            showError("deleteFailed", R"(Could not delete "%s".)", name);
            return false;
        }
        return true;
    });
}

auto FileActions::checkNameValid(const wxString& name) const -> bool {
    if (name.IsEmpty() || name == "." || name == ".." || name.find_first_of(R"(\/:*?"<>|)") != wxString::npos) {
        showError("invalidName", "Invalid name: %s", name);
        return false;
    }
    return true;
}

auto FileActions::checkName(const wxString& name, const wxString& dir, const wxString& ignorePath) const -> bool {
    if (!checkNameValid(name)) {
        return false;
    }
    std::error_code ec;
    const auto candidate = toFsPath(dir) / toFsPath(name);
    if (std::filesystem::exists(candidate, ec)) {
        // A rename must not collide with itself: on a case-insensitive
        // filesystem the candidate resolves to the same file being renamed,
        // which is not a real conflict.
        const bool isSelf = !ignorePath.IsEmpty()
                         && std::filesystem::equivalent(candidate, toFsPath(ignorePath), ec);
        if (!isSelf) {
            showError("nameExists", R"(An item named "%s" already exists.)", name);
            return false;
        }
    }
    return true;
}

auto FileActions::isSupportedFile(const wxString& path) const -> bool {
    // Match the bare name against the editor-type globs (Makefile, README, etc.
    // are extensionless), delegating to the single matcher next to the patterns.
    return m_ctx.getConfigManager().isEditorFile(wxFileName(path).GetFullName());
}

// ---------------------------------------------------------------------------
// Texts
// ---------------------------------------------------------------------------

auto FileActions::text(const char* key, const wxString& fallback) const -> wxString {
    return m_ctx.getConfigManager().locale().get_or(wxString("fileBrowserContext.") + key, fallback);
}

void FileActions::showError(const char* key, const wxString& fallback, const wxString& name) const {
    wxMessageBox(
        wxString::Format(text(key, fallback), name),
        text("errorTitle", "Error"), wxOK | wxICON_ERROR, m_window
    );
}

auto FileActions::revealLabel() const -> wxString {
#ifdef __WXMSW__
    return text("showInExplorer", "Show in Explorer");
#elif defined(__WXMAC__)
    return text("showInFinder", "Reveal in Finder");
#else
    return text("showInFileManager", "Show in File Manager");
#endif
}

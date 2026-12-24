//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "help/HelpManager.hpp"
#include "app/Context.hpp"
#include "config/ConfigManager.hpp"
#include "document/Document.hpp"
#include "document/DocumentManager.hpp"
#include "editor/Editor.hpp"
#include "ui/UIManager.hpp"
#include "ui/controls/Layout.hpp"
#ifdef __WXMSW__
#include <htmlhelp.h>
#include <wx/dynlib.h>
#endif
using namespace fbide;

#ifdef __WXMSW__
namespace fbide {

/**
 * Runs HTML Help in single-threaded mode for the lifetime of the object.
 *
 * By default HTML Help creates its windows on a worker thread. A keyword
 * lookup that matches several topics (F1 on `function`) shows the modal
 * "Topics Found" dialog on that worker thread, owned by our main frame,
 * while the UI thread sits blocked inside `HtmlHelp()` waiting for the
 * choice. The dialog needs its owner's thread to pump messages, so the two
 * threads deadlock and the IDE hangs.
 *
 * `HH_INITIALIZE` keeps every HTML Help window on the calling (UI) thread,
 * so the dialog runs its own modal loop there. Single-threaded mode
 * requires feeding queued messages through `HH_PRETRANSLATEMESSAGE`; a
 * thread-local `WH_GETMESSAGE` hook does that for wx's main loop and any
 * nested modal loop alike.
 *
 * **Owned by:** `HelpManager`.
 * **Threading:** UI thread only — create and destroy on the UI thread.
 */
class HtmlHelpSession final {
public:
    NO_COPY_AND_MOVE(HtmlHelpSession)

    HtmlHelpSession() {
        if (!m_library.Load("hhctrl.ocx", wxDL_VERBATIM | wxDL_QUIET)) {
            return;
        }
        s_htmlHelp = reinterpret_cast<HtmlHelpFn>(m_library.GetSymbol("HtmlHelpW"));
        if (s_htmlHelp == nullptr) {
            return;
        }
        s_htmlHelp(nullptr, nullptr, HH_INITIALIZE, reinterpret_cast<DWORD_PTR>(&m_cookie));
        m_hook = SetWindowsHookEx(WH_GETMESSAGE, &HtmlHelpSession::getMessageHook, nullptr, GetCurrentThreadId());
    }

    ~HtmlHelpSession() {
        if (m_hook != nullptr) {
            UnhookWindowsHookEx(m_hook);
        }
        if (s_htmlHelp != nullptr) {
            s_htmlHelp(nullptr, nullptr, HH_CLOSE_ALL, 0);
            s_htmlHelp(nullptr, nullptr, HH_UNINITIALIZE, m_cookie);
            s_htmlHelp = nullptr;
        }
    }

private:
    using HtmlHelpFn = HWND(WINAPI*)(HWND, LPCWSTR, UINT, DWORD_PTR);

    /// Give HTML Help first look at every message removed from the queue;
    /// a message it consumes is turned into `WM_NULL` so nothing else acts on it.
    static auto CALLBACK getMessageHook(const int code, const WPARAM wParam, const LPARAM lParam) -> LRESULT {
        if (code == HC_ACTION && wParam == PM_REMOVE && s_htmlHelp != nullptr) {
            auto* msg = reinterpret_cast<MSG*>(lParam);
            if (s_htmlHelp(nullptr, nullptr, HH_PRETRANSLATEMESSAGE, reinterpret_cast<DWORD_PTR>(msg)) != nullptr) {
                msg->message = WM_NULL;
            }
        }
        return CallNextHookEx(nullptr, code, wParam, lParam);
    }

    static inline HtmlHelpFn s_htmlHelp = nullptr; ///< `HtmlHelpW`, valid while a session lives.
    wxDynamicLibrary m_library;                    ///< Keeps hhctrl.ocx loaded.
    DWORD_PTR m_cookie = 0;                        ///< Cookie for `HH_UNINITIALIZE`.
    HHOOK m_hook = nullptr;                        ///< Thread-local message hook.
};

} // namespace fbide
#endif

namespace {
constexpr auto FREEBASIC_WIKI_URL = "https://www.freebasic.net/wiki/";

#ifdef __WXMSW__
auto isChmBlocked(const wxString& path) -> bool {
    const auto zoneStream = path + ":Zone.Identifier";
    const HANDLE handle = CreateFile(
        zoneStream.wc_str(), GENERIC_READ, FILE_SHARE_READ,
        nullptr, OPEN_EXISTING, 0, nullptr
    );
    if (handle == INVALID_HANDLE_VALUE) {
        return false;
    }
    CloseHandle(handle);
    return true;
}

void buildChmBlockedContent(Layout<wxDialog>& dlg, const wxString& fileName) {
    const auto title = dlg.label("Help file is locked");
    title->SetFont(title->GetFont().Bold());

    dlg.label(
        "The file \"" + fileName + "\" is currently locked\n"
                                   "by Windows. You can unlock it by right-clicking the\n"
                                   "file, opening Properties, and clicking Unblock."
    );

    dlg.add(make_unowned<wxHyperlinkCtrl>(
        dlg.currentParent(), wxID_ANY,
        "More info",
        "https://www.helpscribble.com/chmnetwork.html"
    ));
}

void showChmBlockedWarning(wxWindow* parent, const wxString& fileName) {
    Layout<wxDialog> dlg(
        parent, wxID_ANY, "Help file is locked",
        wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE
    );

    buildChmBlockedContent(dlg, fileName);
    dlg.add(dlg.CreateStdDialogButtonSizer(wxOK));
    dlg.spacer();

    dlg.SetSizerAndFit(dlg.currentSizer());
    dlg.CentreOnParent();
    dlg.ShowModal();
}

auto showChmBlockedWithWikiOption(wxWindow* parent, const wxString& fileName) -> bool {
    Layout<wxDialog> dlg(
        parent, wxID_ANY, "Help file is locked",
        wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE
    );

    buildChmBlockedContent(dlg, fileName);

    dlg.hbox({ .margin = false }, [&] {
        dlg.currentSizer()->AddStretchSpacer();
        dlg.button("Open Online Wiki", { .expand = false }, wxID_OK);
        dlg.button("", { .expand = false }, wxID_CANCEL);
    });
    dlg.spacer();

    dlg.SetSizerAndFit(dlg.currentSizer());
    dlg.CentreOnParent();
    return dlg.ShowModal() == wxID_OK;
}
#endif
} // namespace

HelpManager::HelpManager(Context& ctx)
: m_ctx(ctx) {}

HelpManager::~HelpManager() = default;

void HelpManager::open() {
    wxString query;
    if (const auto* doc = m_ctx.getDocumentManager().getActive()) {
        if (const auto* editor = doc->getEditor()) {
            query = editor->getKeywordAtCursor();
        }
    }

#ifdef __WXMSW__
    if (openChm(query)) {
        return;
    }
#endif

    openWiki(query);
}

void HelpManager::openWiki(const wxString& query) {
    wxString url = FREEBASIC_WIKI_URL;
    if (!query.empty()) {
        auto pageName = query;
        if (pageName.StartsWith("#")) {
            pageName = pageName.Mid(1);
        }
        if (!pageName.empty()) {
            pageName[0] = wxToupper(pageName[0]);
        }
        url += "KeyPg" + pageName;
    }
    wxLaunchDefaultBrowser(url);
}

#ifdef __WXMSW__
auto HelpManager::verifyHelpFileAccessible(wxWindow* parent, const wxString& path) -> bool {
    if (path.empty() || !wxFileExists(path)) {
        return true;
    }

    if (isChmBlocked(path)) {
        showChmBlockedWarning(parent, wxFileName(path).GetFullName());
        return false;
    }
    return true;
}

auto HelpManager::openChm(const wxString& query) -> bool {
    const wxString helpFile = m_ctx.getConfigManager().config().get_or("paths.helpFile", "");
    if (helpFile.empty()) {
        return false;
    }

    const auto helpPath = toWxString(m_ctx.getConfigManager().absolute(toFsPath(helpFile)));
    if (!wxFileExists(helpPath)) {
        return false;
    }

    if (isChmBlocked(helpPath)) {
        return not showChmBlockedWithWikiOption(
            m_ctx.getUIManager().getMainFrame(),
            wxFileName(helpPath).GetFullName()
        );
    }

    if (!m_help) {
        // Must precede the first HtmlHelp() call so every help window lives
        // on the UI thread. See HtmlHelpSession.
        m_session = std::make_unique<HtmlHelpSession>();
        m_help = std::make_unique<wxCHMHelpController>(m_ctx.getUIManager().getMainFrame());
        m_help->Initialize(helpPath);
    }

    if (!query.empty()) {
        m_help->KeywordSearch(query);
    } else {
        m_help->DisplayContents();
    }
    return true;
}
#endif

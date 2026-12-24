//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "utils/PlatformTrash.hpp"

#if defined(_WIN32)

#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <windows.h>

namespace {
struct ComRelease final {
    void operator()(IUnknown* object) const { object->Release(); }
};
template<typename T>
using ComPtr = std::unique_ptr<T, ComRelease>;

/// Stops the deletion of what can't go to the Recycle Bin. Windows deletes that
/// permanently and without asking, also with FOF_ALLOWUNDO.
/// Lives on the stack, longer than the operation, so it isn't reference counted.
class RecycleOnly final : public IFileOperationProgressSink {
public:
    virtual ~RecycleOnly() = default;

    STDMETHODIMP PreDeleteItem(const DWORD flags, IShellItem* /*item*/) override {
        return (flags & TSF_DELETE_RECYCLE_IF_POSSIBLE) != 0 ? S_OK : E_ABORT;
    }

    STDMETHODIMP QueryInterface(REFIID iid, void** object) override {
        if (iid != __uuidof(IUnknown) && iid != __uuidof(IFileOperationProgressSink)) {
            *object = nullptr;
            return E_NOINTERFACE;
        }
        *object = static_cast<IFileOperationProgressSink*>(this);
        return S_OK;
    }
    auto STDMETHODCALLTYPE AddRef() -> ULONG override { return 1; }
    auto STDMETHODCALLTYPE Release() -> ULONG override { return 1; }

    // The rest of the interface is of no interest here.
    STDMETHODIMP StartOperations() override { return S_OK; }
    STDMETHODIMP FinishOperations(HRESULT) override { return S_OK; }
    STDMETHODIMP PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    STDMETHODIMP PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    STDMETHODIMP PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    STDMETHODIMP PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    STDMETHODIMP PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    STDMETHODIMP PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    STDMETHODIMP PostDeleteItem(DWORD, IShellItem*, HRESULT, IShellItem*) override { return S_OK; }
    STDMETHODIMP PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    STDMETHODIMP PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override { return S_OK; }
    STDMETHODIMP UpdateProgress(UINT, UINT) override { return S_OK; }
    STDMETHODIMP ResetTimer() override { return S_OK; }
    STDMETHODIMP PauseTimer() override { return S_OK; }
    STDMETHODIMP ResumeTimer() override { return S_OK; }
};
} // namespace

auto fbide::moveToTrash(const std::filesystem::path& path) -> bool {
    RecycleOnly recycleOnly;

    IFileOperation* rawOperation = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(FileOperation), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&rawOperation)))) {
        return false;
    }
    const ComPtr<IFileOperation> operation(rawOperation);

    IShellItem* rawItem = nullptr;
    auto native = path;
    if (FAILED(SHCreateItemFromParsingName(native.make_preferred().c_str(), nullptr, IID_PPV_ARGS(&rawItem)))) {
        return false;
    }
    const ComPtr<IShellItem> item(rawItem);

    // A failure such as a file in use counts as aborted, not as an error.
    BOOL aborted = FALSE;
    return SUCCEEDED(operation->SetOperationFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT))
        && SUCCEEDED(operation->DeleteItem(item.get(), &recycleOnly))
        && SUCCEEDED(operation->PerformOperations())
        && SUCCEEDED(operation->GetAnyOperationsAborted(&aborted))
        && aborted == FALSE;
}

#elif !defined(__APPLE__)

// Linux / other Unix: defer to the desktop's trash via `gio trash` (GLib/GIO,
// present on all mainstream desktops). The argv form avoids shell quoting.
auto fbide::moveToTrash(const std::filesystem::path& path) -> bool {
    wxArrayString argv;
    argv.Add("gio");
    argv.Add("trash");
    argv.Add("--");
    argv.Add(wxString::FromUTF8(path.string()));
    return wxExecute(argv, wxEXEC_SYNC) == 0;
}

#endif
// On Apple platforms moveToTrash is defined in PlatformTrash.mm.

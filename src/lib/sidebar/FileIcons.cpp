//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "FileIcons.hpp"
#include <wx/dirctrl.h>
#ifdef __WXOSX__
#include "MacFileIcons.hpp"
#endif
using namespace fbide;

#ifdef __WXOSX__
namespace {
// wxWidgets draws generic glyphs on macOS, so add the native (NSWorkspace) icons
// to its image list.
auto addNativeIcon(const std::function<wxBitmap(int)>& render) -> std::optional<int> {
    auto* images = FileIcons::images();
    int width = 16;
    int height = 16;
    images->GetSize(0, width, height);
    const wxBitmap bmp = render(width);
    return bmp.IsOk() ? std::optional { images->Add(bmp) } : std::nullopt;
}
} // namespace
#endif

auto FileIcons::images() -> wxImageList* {
    return wxTheFileIconsTable->GetSmallImageList();
}

auto FileIcons::folder(const bool open) -> int {
#ifdef __WXOSX__
    // One icon for both states, like Finder.
    static const auto native = addNativeIcon([](const int size) { return nativeFolderIcon(size); });
    if (native.has_value()) {
        return *native;
    }
#endif
    return open ? wxFileIconsTable::folder_open : wxFileIconsTable::folder;
}

auto FileIcons::file(const wxString& name) -> int {
    const wxString ext = wxFileName(name).GetExt().Lower();
#ifdef __WXOSX__
    static std::unordered_map<wxString, std::optional<int>> cache;
    auto [it, added] = cache.try_emplace(ext);
    if (added) {
        it->second = addNativeIcon([&ext](const int size) { return nativeFileIcon(ext, size); });
    }
    if (it->second.has_value()) {
        return *it->second;
    }
#endif
    return ext.empty() ? static_cast<int>(wxFileIconsTable::file) : wxTheFileIconsTable->GetIconID(ext);
}

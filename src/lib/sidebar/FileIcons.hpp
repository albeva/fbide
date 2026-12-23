//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"

namespace fbide {

/**
 * The icons that the system shows for files and folders, as indexes into one
 * image list. The list is the one wxWidgets keeps for its directory controls, so
 * the file browser and the project tree use the same icons. Each file type is
 * looked up once, on first use.
 */
class FileIcons final {
public:
    /// The image list. Shared: a control must not take ownership of it.
    [[nodiscard]] static auto images() -> wxImageList*;

    /// Index of the folder icon, closed or open.
    [[nodiscard]] static auto folder(bool open = false) -> int;

    /// Index of the icon for the type of the file named `name` (a path will do).
    [[nodiscard]] static auto file(const wxString& name) -> int;

    /// Index of the red icon for a file or folder that is not on disk.
    [[nodiscard]] static auto missing(bool folder) -> int;
};

} // namespace fbide

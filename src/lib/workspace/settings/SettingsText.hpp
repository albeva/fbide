//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"

/// How the Project Settings dialog shows build settings and reads them back.
namespace fbide {
class Context;
class Project;

/// A list as text with one item per line, and back. Empty lines and spaces around
/// an item don't count.
[[nodiscard]] auto joinLines(const std::vector<wxString>& items) -> wxString;
[[nodiscard]] auto splitLines(const wxString& text) -> std::vector<wxString>;

/// A folder as the `.fbp` has it: with '/', and without the spaces and quotes
/// around it that come with pasted text.
[[nodiscard]] auto cleanFolder(const wxString& text) -> wxString;

/// How the `.fbp` names the existing `folder`: relative to `root`, or absolute when
/// that isn't possible because it is on another drive.
[[nodiscard]] auto relativeFolder(const std::filesystem::path& root, const std::filesystem::path& folder) -> wxString;

/// The same for a file.
[[nodiscard]] auto relativeFile(const std::filesystem::path& root, const std::filesystem::path& file) -> wxString;

/// Whether a file or folder can have this `name`, on any system.
[[nodiscard]] auto isValidFileName(const wxString& name) -> bool;

/// Whether it is empty or a valid file name when the tags in it are replaced.
[[nodiscard]] auto isValidOutputName(wxString name) -> bool;

/// The `#cmdline` options in the main file of `project`, with the name of the file. Empty when there are none.
[[nodiscard]] auto describeSourceOptions(const Context& ctx, const Project& project) -> wxString;

} // namespace fbide

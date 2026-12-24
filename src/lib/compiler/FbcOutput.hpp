//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"

namespace fbide {

/// How bad a line of compiler output is.
enum class FbcSeverity : std::uint8_t {
    None, ///< Not a message about a source file.
    Note, ///< Of gcc: explains the message before or after it.
    Warning,
    Error,
};

/// One line of compiler output.
struct FbcMessage final {
    std::filesystem::path file {}; ///< Source file. Empty for severity `None`, and for some notes.
    int line = -1;                 ///< Line in the file, -1 if the message has none.
    FbcSeverity severity = FbcSeverity::None;
    int number = -1;  ///< Number of the error or warning, -1 when it is not from fbc.
    wxString text {}; ///< The message. The whole line for severity `None`.
};

/// What `fbc -showincludes` printed.
struct FbcIncludes final {
    std::vector<std::filesystem::path> files; ///< Included files, each once, in the order they were first seen.
    wxArrayString other;                      ///< Lines that are not part of the include tree, such as messages.
};

/// Where the objects come from that are linked.
struct LinkedObjects final {
    std::string folder {}; ///< What the name of each object starts with, as the linker gets it, in UTF-8. Ends with a separator.
    /// The source of each object, by the rest of that name. Also by the `spellingKey` of the source.
    std::unordered_map<wxString, std::filesystem::path> sources {};
};

/// Parse a line such as `src\a.bas(3) warning 4(2): text`, or one of gcc or the assembler, such as
/// `a.c:3:7: warning: text`. A relative file name starts at `directory`, the one that the
/// compiler was started in. Doesn't access the disk.
[[nodiscard]] auto parseFbcLine(const wxString& line, const std::filesystem::path& directory) -> FbcMessage;

/// Parse the output of a `fbc -showincludes` run that compiled `source`. Both it
/// and relative file names start at `directory`. The source and files that were
/// not found are left out. Doesn't access the disk.
[[nodiscard]] auto parseFbcIncludes(
    const wxArrayString& output,
    const std::filesystem::path& directory,
    const std::filesystem::path& source
) -> FbcIncludes;

/// Parse a line that the linker wrote. Where it names one of `objects` the message
/// has the source instead. The line in the source is only known for a program with
/// debug information. Relative names start at `directory`. Doesn't access the disk.
[[nodiscard]] auto parseLinkerLine(
    const wxString& line,
    const std::filesystem::path& directory,
    const LinkedObjects& objects
) -> FbcMessage;

} // namespace fbide

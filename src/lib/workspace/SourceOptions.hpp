//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "BuildSettings.hpp"

namespace fbide {

/// What the `#cmdline` directives in the main file of a project say about its output. They count more
/// than the command line of fbc, so FBIde has to know them. Everything else in them only matters to fbc.
struct SourceOptions final {
    wxString text {};                                      ///< All of the options, to show them.
    std::optional<BuildSettings::OutputType> type {};      ///< From `-dll` or `-lib`.
    wxString output {};                                    ///< From `-x`: the file, relative to the project root. Empty when not set.
    std::optional<TargetSettings::Subsystem> subsystem {}; ///< From `-s`.
    std::vector<wxString> files {};                        ///< Sources and other files to build too, relative to the project root.

    auto operator==(const SourceOptions&) const -> bool = default;
};

/// Read them from `text`, which fbc has written with `-pp`. That has the directives that count, one in each
/// line, with conditions and macros resolved. Files with further options are read relative to `root`.
[[nodiscard]] auto parseSourceOptions(std::string_view text, const std::filesystem::path& root) -> SourceOptions;

/// Whether `source` may have a `#cmdline`. Doesn't tell code from comments.
[[nodiscard]] auto mentionsCmdline(std::string_view source) -> bool;

/// Split the text of a `#cmdline` as fbc does: at spaces, except between double or single quotes. There is
/// no way to have a quote in quotes of the same kind.
[[nodiscard]] auto splitCmdline(const wxString& text) -> std::vector<wxString>;

} // namespace fbide

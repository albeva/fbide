//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "workspace/BuildSettings.hpp"

namespace fbide {

/// What a compiler says about the programs it makes, see `CompilerManager::askSystem`.
struct FbcSystemInfo final {
    FbcSystem system;
    std::unordered_set<std::string> defines; ///< From `parseFbcDefines`.
    wxString version {};                     ///< From `parseFbcVersion`.
};

/// Find the line that fbc writes with `-v`, such as `target:  win64, x86-64, 64bit`.
/// Systems without a family of their own get the one that is most like them.
[[nodiscard]] auto parseFbcSystem(const wxArrayString& lines) -> std::optional<FbcSystem>;

/// Find the line that fbc writes with `-v`, such as `FreeBASIC Compiler - Version 1.10.1
/// (2023-12-24), built for win64 (64bit)`. Empty when there is none.
[[nodiscard]] auto parseFbcVersion(const wxArrayString& lines) -> wxString;

/// Whether the compiler with this `version`, from `parseFbcVersion`, has the directive `#cmdline`, and the
/// option to ignore it. That came with 1.09. True when the version can't be read.
[[nodiscard]] auto knowsCmdline(const wxString& version) -> bool;

/// The system FBIde runs on, for when the compiler gives no answer.
[[nodiscard]] auto hostSystem() -> FbcSystem;

/// Parse the `FBDEF <name>` lines emitted by the fbc-defines probe stub
/// (resources/ide/fbc-defines.bas) into a set of lowercased define names.
///
/// Each `#print FBDEF <name>` produces a line containing the marker `FBDEF`
/// followed by one predefined symbol; the symbol after the marker is taken and
/// any compiler-added prefix (a source location) or trailing tokens are ignored.
/// Lines without the marker are skipped. Names are lowercased to match
/// FreeBASIC's case-insensitive symbols.
[[nodiscard]] auto parseFbcDefines(const wxArrayString& lines) -> std::unordered_set<std::string>;

} // namespace fbide

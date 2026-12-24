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

/// A flag of fbc that has a checkbox.
struct KnownFlag final {
    /// Which flags exclude each other: those with the same value, except `None`.
    enum class Group : std::uint8_t {
        None,
        Checks,
        Warnings,
        Optimization,
        Backend,
        Dialect,
    };

    const char* flag;    ///< As on the command line.
    const char* key;     ///< Key of the text in the locale section `project/settings/flags`.
    const char* section; ///< Key of the title that it stands under, in the same place.
    Group group = Group::None;
};

/// In the order in which the dialog lists them, with those that the profiles have at
/// first on top. `-static` is not here, as linking with it fails on Windows.
inline constexpr std::array kKnownFlags {
    KnownFlag { "-g", "g", "debugging" },
    KnownFlag { "-e", "e", "debugging", KnownFlag::Group::Checks },
    KnownFlag { "-ex", "ex", "debugging", KnownFlag::Group::Checks },
    KnownFlag { "-exx", "exx", "debugging", KnownFlag::Group::Checks },
    KnownFlag { "-nostrip", "nostrip", "debugging" },
    KnownFlag { "-profile", "profile", "debugging" },
    KnownFlag { "-O 1", "o1", "optimization", KnownFlag::Group::Optimization },
    KnownFlag { "-O 2", "o2", "optimization", KnownFlag::Group::Optimization },
    KnownFlag { "-O 3", "o3", "optimization", KnownFlag::Group::Optimization },
    KnownFlag { "-w all", "wAll", "warnings", KnownFlag::Group::Warnings },
    KnownFlag { "-w pedantic", "wPedantic", "warnings", KnownFlag::Group::Warnings },
    KnownFlag { "-w none", "wNone", "warnings", KnownFlag::Group::Warnings },
    KnownFlag { "-w error", "wError", "warnings" }, // works together with the others
    KnownFlag { "-gen gas", "genGas", "code", KnownFlag::Group::Backend },
    KnownFlag { "-gen gas64", "genGas64", "code", KnownFlag::Group::Backend },
    KnownFlag { "-gen gcc", "genGcc", "code", KnownFlag::Group::Backend },
    KnownFlag { "-mt", "mt", "code" },
    KnownFlag { "-R", "keepSource", "code" },
    KnownFlag { "-lang fblite", "langFblite", "code", KnownFlag::Group::Dialect },
    KnownFlag { "-lang qb", "langQb", "code", KnownFlag::Group::Dialect },
};

/// `BuildLayer::flags` as the dialog shows it: which checkboxes are ticked, and
/// everything else as text.
struct FlagView final {
    std::array<bool, kKnownFlags.size()> ticked {};
    wxString others {};

    auto operator==(const FlagView&) const -> bool = default;

    /// Tick or untick the flag at `index` of `kKnownFlags`. Ticking it unticks the
    /// others of its group.
    void tick(std::size_t index, bool on);

    /// Replace `others` with what the user typed. Flags in it that have a checkbox
    /// tick that instead.
    void setOthers(const wxString& text);
};

/// How to show `flags`.
[[nodiscard]] auto splitFlags(const wxString& flags) -> FlagView;

/// `flags` changed to what `view` shows. They stay as they are when that is the
/// same. Else the ones that remain keep their order, new ones are added at the end,
/// and other flags that were edited stand together where the first of them was.
[[nodiscard]] auto joinFlags(const wxString& flags, const FlagView& view) -> wxString;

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

/// Whether a file can have this output `name`, on any system. Tags may be in it.
[[nodiscard]] auto isValidOutputName(wxString name) -> bool;

} // namespace fbide

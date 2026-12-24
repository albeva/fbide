//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"

/// The flags for fbc in the settings of a project, as text like on the command line.
namespace fbide {
class Value;

/// A flag of fbc that has a checkbox in the Project Settings dialog.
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

/// In the order in which the dialog lists them, with those that a new project uses on
/// top. `-static` is not here, as linking with it fails on Windows.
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

/// Flags as the dialog shows them: which checkboxes are ticked, and everything else
/// as text.
struct FlagView final {
    std::array<bool, kKnownFlags.size()> ticked {};
    wxString others {};

    auto operator==(const FlagView&) const -> bool = default;
};

/// How to show `flags`.
[[nodiscard]] auto splitFlags(const wxString& flags) -> FlagView;

/// `flags` changed to what `view` shows. They stay as they are when that is the
/// same. Else the ones that remain keep their order, new ones are added at the end,
/// and other flags that were edited stand together where the first of them was.
[[nodiscard]] auto joinFlags(const wxString& flags, const FlagView& view) -> wxString;

/// The flags of a target, given those of *Default*, the `own` ones, and the ones of
/// *Default* that are turned `off`. fbc can't undo most flags, so what an own one
/// replaces is left out: the one that it excludes, and all without a checkbox when
/// there is an own one without.
[[nodiscard]] auto combineFlags(const wxString& defaults, const wxString& own, const wxString& off) -> wxString;

/// Turn the flag at `index` of `kKnownFlags` on or off for a target with these `own`
/// flags, and with these ones of *Default* turned `off`. Turning it on turns off the ones that it
/// excludes. Keeps only what differs from `defaults`, so doing the opposite goes back to those.
/// For *Default* itself, `defaults` is empty.
void changeFlag(const wxString& defaults, wxString& own, wxString& off, std::size_t index, bool on);

/// The same for the flags without a checkbox, which become `text`. A flag in it that has
/// a checkbox is turned on instead.
void changeOtherFlags(const wxString& defaults, wxString& own, wxString& off, const wxString& text);

/// Whether the `option` of fbc has the next argument as its value, whatever that is.
[[nodiscard]] auto takesValue(const wxString& option) -> bool;

/// A flag that can't be used in the settings of a project.
struct RefusedFlag final {
    wxString flag;
    const char* reason; ///< Key of the text in the locale section `project/build/refused`.
};

/// The first of `flags` that FBIde sets itself or that breaks a build.
[[nodiscard]] auto findRefusedFlag(const wxString& flags) -> std::optional<RefusedFlag>;

/// Says which one of `flags` can't be used and why, in the language of `locale`.
/// Empty when there is none.
[[nodiscard]] auto describeRefusedFlag(const wxString& flags, const Value& locale) -> wxString;

} // namespace fbide

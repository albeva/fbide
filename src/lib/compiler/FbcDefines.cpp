//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "FbcDefines.hpp"
using namespace fbide;

namespace {

auto toLower(std::string str) -> std::string {
    std::ranges::transform(str, str.begin(), [](unsigned char chr) { return static_cast<char>(std::tolower(chr)); });
    return str;
}

// `name` has the system in front, as in "linux-x86_64" and "win32-aarch64".
auto platformOf(const wxString& name) -> BuildPlatform {
    if (name.StartsWith("win") || name.StartsWith("cygwin")) {
        return BuildPlatform::Windows;
    }
    if (name.StartsWith("dos")) {
        return BuildPlatform::Dos;
    }
    if (name.StartsWith("darwin")) {
        return BuildPlatform::MacOS;
    }
    if (name.BeforeFirst('-').EndsWith("bsd") || name.StartsWith("dragonfly")) {
        return BuildPlatform::FreeBSD;
    }
    return BuildPlatform::Linux;
}

} // namespace

auto fbide::parseFbcTarget(const wxArrayString& lines) -> std::optional<BuildTarget> {
    for (const auto& line : lines) {
        if (wxString rest; line.StartsWith("target:", &rest)) {
            if (const auto name = rest.BeforeFirst(',').Strip(wxString::both); !name.empty()) {
                return BuildTarget { .name = name, .platform = platformOf(name) };
            }
        }
    }
    return std::nullopt;
}

auto fbide::parseFbcVersion(const wxArrayString& lines) -> wxString {
    const auto it = std::ranges::find_if(lines, [](const wxString& line) { return line.StartsWith("FreeBASIC Compiler"); });
    return it != lines.end() ? *it : wxString {};
}

auto fbide::hostTarget() -> BuildTarget {
#if defined(__WXMSW__)
    return { .name = wxIsPlatform64Bit() ? "win64" : "win32", .platform = BuildPlatform::Windows };
#elif defined(__WXOSX__)
    return { .name = "darwin", .platform = BuildPlatform::MacOS };
#elif defined(__FREEBSD__)
    return { .name = "freebsd", .platform = BuildPlatform::FreeBSD };
#else
    return { .name = "linux", .platform = BuildPlatform::Linux };
#endif
}

auto fbide::parseFbcDefines(const wxArrayString& lines) -> std::unordered_set<std::string> {
    constexpr std::string_view marker = "FBDEF ";
    constexpr std::string_view layout = " \t\r\n";

    std::unordered_set<std::string> defines;
    for (const auto& wline : lines) {
        const std::string line = wline.utf8_string();
        const auto pos = line.find(marker);
        if (pos == std::string::npos) {
            continue;
        }
        std::string_view rest { line };
        rest.remove_prefix(pos + marker.size());
        const auto start = rest.find_first_not_of(layout);
        if (start == std::string_view::npos) {
            continue;
        }
        rest.remove_prefix(start);
        rest = rest.substr(0, rest.find_first_of(layout));
        if (!rest.empty()) {
            defines.insert(toLower(std::string { rest }));
        }
    }
    return defines;
}

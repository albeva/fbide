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
auto familyOf(const wxString& name) -> FbcSystem::Family {
    if (name.StartsWith("win") || name.StartsWith("cygwin")) {
        return FbcSystem::Family::Windows;
    }
    if (name.StartsWith("dos")) {
        return FbcSystem::Family::Dos;
    }
    if (name.StartsWith("darwin")) {
        return FbcSystem::Family::MacOS;
    }
    if (name.BeforeFirst('-').EndsWith("bsd") || name.StartsWith("dragonfly")) {
        return FbcSystem::Family::FreeBSD;
    }
    return FbcSystem::Family::Linux;
}

} // namespace

auto fbide::parseFbcSystem(const wxArrayString& lines) -> std::optional<FbcSystem> {
    for (const auto& line : lines) {
        if (wxString rest; line.StartsWith("target:", &rest)) {
            if (const auto name = rest.BeforeFirst(',').Strip(wxString::both); !name.empty()) {
                return FbcSystem { .name = name, .family = familyOf(name) };
            }
        }
    }
    return std::nullopt;
}

auto fbide::parseFbcVersion(const wxArrayString& lines) -> wxString {
    const auto it = std::ranges::find_if(lines, [](const wxString& line) { return line.StartsWith("FreeBASIC Compiler"); });
    return it != lines.end() ? *it : wxString {};
}

auto fbide::knowsCmdline(const wxString& version) -> bool {
    const auto number = version.AfterFirst('.');
    long major = 0;
    long minor = 0;
    if (!version.BeforeFirst('.').AfterLast(' ').ToLong(&major) || !number.substr(0, number.find_first_not_of("0123456789")).ToLong(&minor)) {
        return true;
    }
    return major > 1 || (major == 1 && minor >= 9);
}

auto fbide::hostSystem() -> FbcSystem {
#if defined(__WXMSW__)
    return { .name = wxIsPlatform64Bit() ? "win64" : "win32", .family = FbcSystem::Family::Windows };
#elif defined(__WXOSX__)
    return { .name = "darwin", .family = FbcSystem::Family::MacOS };
#elif defined(__FREEBSD__)
    return { .name = "freebsd", .family = FbcSystem::Family::FreeBSD };
#else
    return { .name = "linux", .family = FbcSystem::Family::Linux };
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

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "FbcOutput.hpp"
#include <charconv>
#include "document/DocumentPath.hpp"
using namespace fbide;

namespace {

/// Remove `prefix` from the start of `text`, if it is there.
auto take(std::string_view& text, const std::string_view prefix) -> bool {
    if (!text.starts_with(prefix)) {
        return false;
    }
    text.remove_prefix(prefix.size());
    return true;
}

/// Remove the number at the start of `text`. -1 if there is none.
auto takeNumber(std::string_view& text) -> int {
    int value = -1;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc {}) {
        return -1;
    }
    text.remove_prefix(static_cast<std::size_t>(end - text.data()));
    return value;
}

/// The path of `name`, UTF-8 text from the output of a compiler that ran in `directory`.
auto resolve(const std::filesystem::path& directory, const std::string_view name) -> std::filesystem::path {
    return (directory / toFsPath(wxString::FromUTF8(name.data(), name.size()))).lexically_normal();
}

} // namespace

auto fbide::parseFbcLine(const wxString& line, const std::filesystem::path& directory) -> FbcMessage {
    const std::string utf8 = line.utf8_string();
    const std::string_view view { utf8 };

    // "file(line) error 42: text" or "file(line) warning 4(2): text". A file name
    // can have parentheses of its own, so try each one until the rest fits.
    for (auto open = view.find('('); open != std::string_view::npos; open = view.find('(', open + 1)) {
        auto rest = view.substr(open + 1);
        const int lineNr = takeNumber(rest); // "()" when there is no line
        if (open == 0 || !take(rest, ") ")) {
            continue;
        }
        auto severity = FbcSeverity::None;
        if (take(rest, "error ")) {
            severity = FbcSeverity::Error;
        } else if (take(rest, "warning ")) {
            severity = FbcSeverity::Warning;
        } else {
            continue;
        }
        const int number = takeNumber(rest);
        if (take(rest, "(")) { // level of a warning
            takeNumber(rest);
            take(rest, ")");
        }
        if (number < 0 || !take(rest, ": ")) {
            continue;
        }
        return {
            .file = resolve(directory, view.substr(0, open)),
            .line = lineNr,
            .severity = severity,
            .number = number,
            .text = wxString::FromUTF8(rest.data(), rest.size()),
        };
    }
    return { .text = line };
}

auto fbide::parseFbcIncludes(
    const wxArrayString& output,
    const std::filesystem::path& directory,
    const std::filesystem::path& source
) -> FbcIncludes {
    constexpr std::string_view level = " |  "; // once for each level of the tree
    constexpr std::string_view notFound = " (not found in include dirs)";

    FbcIncludes result;
    const auto root = (directory / source).lexically_normal();
    std::unordered_set<wxString> seen { spellingKey(root) };

    for (const auto& line : output) {
        const std::string utf8 = line.utf8_string();
        std::string_view name { utf8 };
        if (!take(name, level)) {
            // The tree starts with the source itself, not indented.
            if (!samePath(resolve(directory, name), root)) {
                result.other.Add(line);
            }
            continue;
        }
        while (take(name, level)) {}

        if (name.ends_with(notFound)) {
            continue;
        }
        // In parentheses when `#include once` skipped it.
        if (name.starts_with('(') && name.ends_with(')')) {
            name = name.substr(1, name.size() - 2);
        }
        auto file = resolve(directory, name);
        if (seen.insert(spellingKey(file)).second) {
            result.files.push_back(std::move(file));
        }
    }
    return result;
}

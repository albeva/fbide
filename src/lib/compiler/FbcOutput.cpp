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

/// Parse a line of gcc, such as "a.c:3:7: error: text", or of the assembler, "a.asm:3: Error: text".
auto parseGccLine(const std::string_view view, const std::filesystem::path& directory) -> std::optional<FbcMessage> {
    using enum FbcSeverity;
    constexpr std::array<std::pair<std::string_view, FbcSeverity>, 8> kinds { {
        { "error: ", Error },
        { "fatal error: ", Error },
        { "warning: ", Warning },
        { "note: ", Note },
        { "Error: ", Error },
        { "Fatal error: ", Error },
        { "Warning: ", Warning },
        { "Info: ", Note },
    } };
    for (auto colon = view.find(':'); colon != std::string_view::npos; colon = view.find(':', colon + 1)) {
        auto rest = view.substr(colon + 1);
        const int line = takeNumber(rest);
        if (colon == 0 || line < 0) {
            continue;
        }
        if (auto column = rest; take(column, ":") && takeNumber(column) >= 0) {
            rest = column;
        }
        if (!take(rest, ": ")) {
            continue;
        }
        for (const auto& [name, severity] : kinds) {
            if (take(rest, name)) {
                return FbcMessage {
                    .file = resolve(directory, view.substr(0, colon)),
                    .line = line,
                    .severity = severity,
                    .text = wxString::FromUTF8(rest.data(), rest.size()),
                };
            }
        }
    }
    // Lines that say where the next message belongs
    if (view.starts_with("In file included from ") || view.ends_with(": At top level:") || view.ends_with(": Assembler messages:")
        || (view.find(": In function ") != std::string_view::npos && view.ends_with(':'))) {
        return FbcMessage { .severity = Note, .text = wxString::FromUTF8(view.data(), view.size()) };
    }
    return std::nullopt;
}

/// Remove the name of the linker from the start of `text`, such as `C:\fb\bin\ld.exe: `.
auto takeLinker(std::string_view& text) -> bool {
    for (const std::string_view tool : { "ld.exe:", "ar.exe:", "ld:", "ar:" }) {
        const auto pos = text.find(tool);
        if (pos == std::string_view::npos || (pos > 0 && std::string_view("/\\-").find(text[pos - 1]) == std::string_view::npos)) {
            continue;
        }
        text.remove_prefix(pos + tool.size());
        take(text, " ");
        return true;
    }
    return false;
}

/// Remove the name of one of `objects` from the start of `text`. Returns its source, or null.
auto takeObject(std::string_view& text, const LinkedObjects& objects) -> const std::filesystem::path* {
    constexpr std::string_view extension = ".o";
    auto rest = text;
    if (objects.folder.empty() || !take(rest, objects.folder)) {
        return nullptr;
    }
    // The name can have such an extension in the middle, too.
    for (auto end = rest.find(extension); end != std::string_view::npos; end = rest.find(extension, end + 1)) {
        const auto name = rest.substr(0, end + extension.size());
        if (const auto it = objects.sources.find(wxString::FromUTF8(name.data(), name.size())); it != objects.sources.end()) {
            text = rest.substr(name.size());
            return &it->second;
        }
    }
    return nullptr;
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
    return parseGccLine(view, directory).value_or(FbcMessage { .text = line });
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

auto fbide::parseLinkerLine(const wxString& line, const std::filesystem::path& directory, const LinkedObjects& objects) -> FbcMessage {
    const auto utf8 = line.utf8_string();
    std::string_view view { utf8 };
    FbcMessage message;
    if (takeLinker(view)) {
        message.severity = FbcSeverity::Error;
    }
    if (const auto* source = takeObject(view, objects)) {
        // "main.o: in function `X':", "main.o:fake:(.text+0x9): text", or "main.o: text"
        message.file = *source;
        const auto section = view.find(":(");
        if (const auto end = view.find("): "); section < end && end != std::string_view::npos) {
            view.remove_prefix(end + 1);
        }
        take(view, ":");
        take(view, " ");
        // With "in function" it only says where the next line belongs.
        message.severity = view.starts_with("in function") ? FbcSeverity::None : FbcSeverity::Error;
    } else {
        // "C:\project/SRC/MAIN.BAS:4: text"
        for (auto colon = view.find(':'); colon != std::string_view::npos; colon = view.find(':', colon + 1)) {
            auto text = view.substr(colon + 1);
            const int number = takeNumber(text);
            if (colon == 0 || number < 0 || !take(text, ": ")) {
                continue;
            }
            message = { .file = resolve(directory, view.substr(0, colon)), .line = number, .severity = FbcSeverity::Error };
            if (const auto it = objects.sources.find(spellingKey(message.file)); it != objects.sources.end()) {
                message.file = it->second; // the linker has the name in upper case
            }
            view = text;
            break;
        }
    }

    // It can name other objects, such as in "multiple definition of `X'; util.o: first defined here".
    std::string text;
    while (!view.empty()) {
        if (const auto* source = takeObject(view, objects)) {
            text += toWxString(source->lexically_relative(directory)).utf8_string();
        } else {
            text += view.front();
            view.remove_prefix(1);
        }
    }
    message.text = wxString::FromUTF8(text);
    return message;
}

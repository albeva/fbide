//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ResourceScript.hpp"
#include "document/DocumentPath.hpp"
using namespace fbide;
namespace fs = std::filesystem;

namespace {
/// The text of `path` in one of the encodings that a resource compiler reads.
auto readScript(const fs::path& path) -> std::wstring {
    std::ifstream file(path, std::ios::binary);
    std::string bytes { std::istreambuf_iterator<char>(file), {} };
    if (bytes.starts_with("\xFF\xFE")) {
        return wxString(bytes.data() + 2, wxMBConvUTF16LE(), bytes.size() - 2).ToStdWstring();
    }
    if (bytes.starts_with("\xEF\xBB\xBF")) {
        bytes.erase(0, 3);
    }
    const auto text = wxString::FromUTF8(bytes);
    return (text.empty() ? wxString::From8BitData(bytes.data(), bytes.size()) : text).ToStdWstring();
}

/// Collects the files that a script and those that it includes use.
struct FileFinder final {
    fs::path directory;
    std::vector<fs::path> files {};
    std::unordered_set<wxString> seen {}; ///< `spellingKey` of `files` and of the script.

    void scan(const fs::path& script) {
        static constexpr std::wstring_view separators = L" \t\r\n\v\f,<>\"";
        const auto text = readScript(script);
        std::unordered_set<std::wstring_view> words;
        bool isInclude = false;
        for (std::size_t pos = 0; pos < text.size();) {
            const bool isQuoted = text[pos] == L'"';
            pos += isQuoted ? 1 : 0;
            const auto end = std::min(isQuoted ? text.find_first_of(L"\"\n", pos) : text.find_first_of(separators, pos), text.size());
            const auto word = std::wstring_view(text).substr(pos, end - pos);
            pos = isQuoted || end == pos ? end + 1 : end;
            if (word.empty()) {
                continue;
            }
            // There can be very many numbers, and each name is a question to the file system.
            const bool isNumber = !isQuoted && word[0] >= L'0' && word[0] <= L'9' && word.find(L'.') == std::wstring_view::npos;
            if (!isNumber && (words.insert(word).second || isInclude)) {
                add(word, script.parent_path(), isInclude);
            }
            isInclude = word == L"#include" || word == L"include"; // there may be a space after the #
        }
    }

    void add(const std::wstring_view word, const fs::path& folder, const bool isInclude) {
        wxString name(word.data(), word.size());
        name.Replace("\\\\", "\\");
        // A comment, or the name of another computer. Looking for that can take seconds.
        const auto isSlash = [](const wxUniChar ch) { return ch == '/' || ch == '\\'; };
        if (name.length() < 2 || (isSlash(name[0]) && isSlash(name[1]))) {
            return;
        }
        for (const auto& base : { folder, directory }) {
            const auto path = (base / toFsPath(name)).lexically_normal();
            std::error_code ec;
            if (fs::is_regular_file(path, ec) && seen.insert(spellingKey(path)).second) {
                files.push_back(path);
                if (isInclude) {
                    scan(path);
                }
            }
        }
    }
};
} // namespace

auto fbide::findResourceFiles(const fs::path& source, const fs::path& directory) -> std::vector<fs::path> {
    FileFinder finder { .directory = directory };
    finder.seen.insert(spellingKey(source));
    finder.scan(source);
    return std::move(finder.files);
}

auto fbide::takeResourceMessage(const wxArrayString& lines, std::size_t& index, const fs::path& directory) -> std::optional<FbcMessage> {
    const auto resolve = [&](const wxString& name) { return (directory / toFsPath(name)).lexically_normal(); };
    const auto& first = lines[index];
    long number = 0;

    // GoRC has "Error!", then "Line 3 of Resource Script (src/app.RC):-" or "Line 3 of the include
    // file src/more.rc2:-" if it knows that, then the text in one or more lines, then an empty one.
    if (first == "Error!" || first == "Warning!") {
        FbcMessage message { .severity = first == "Error!" ? FbcSeverity::Error : FbcSeverity::Warning };
        for (; index + 1 < lines.size() && !lines[index + 1].empty(); index++) {
            const auto& line = lines[index + 1];
            wxString rest;
            wxString name;
            if (line.StartsWith("Line ", &rest) && rest.BeforeFirst(' ', &rest).ToLong(&number)) {
                if (rest.StartsWith("of Resource Script (", &name)) {
                    message.file = resolve(name.BeforeLast(')'));
                } else if (rest.StartsWith("of the include file ", &name)) {
                    message.file = resolve(name.BeforeLast(':'));
                }
                if (!message.file.empty()) {
                    message.line = static_cast<int>(number);
                    continue;
                }
            }
            message.text += (message.text.empty() ? "" : " ") + line;
        }
        message.text.Replace(":- ", ": ");
        return message;
    }

    // windres has "windres: src/app.rc:3: syntax error"
    constexpr std::size_t kExtension = 3;
    if (const auto colon = first.Lower().find(".rc:"); colon != wxString::npos && colon > 0) {
        wxString rest;
        if (first.Mid(colon + kExtension + 1).BeforeFirst(':', &rest).ToLong(&number)) {
            auto name = first.Left(colon + kExtension);
            if (const auto tool = name.find("windres"); tool != wxString::npos && name.find(": ", tool) != wxString::npos) {
                name = name.Mid(name.find(": ", tool) + 2);
            }
            return FbcMessage { .file = resolve(name), .line = static_cast<int>(number), .severity = FbcSeverity::Error, .text = rest.Trim(false) };
        }
    }
    return std::nullopt;
}

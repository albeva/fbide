//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "SourceOptions.hpp"
#include "BuildFlags.hpp"
#include "utils/PathConversions.hpp"
using namespace fbide;
namespace fs = std::filesystem;

namespace {
constexpr std::string_view kDirective = "#cmdline \"";

/// How deep files with options may name each other. fbc allows more, but nobody needs it.
constexpr int kMaxDepth = 8;

auto decode(const std::string_view text) -> wxString {
    auto decoded = wxString::FromUTF8(text.data(), text.size());
    return decoded.empty() ? wxString(text.data(), wxConvLocal, text.size()) : decoded;
}

/// Calls `visit` for each line, without its end.
template<typename Visit>
void forEachLine(std::string_view text, const Visit& visit) {
    while (!text.empty()) {
        const auto end = std::min(text.find('\n'), text.size());
        auto line = text.substr(0, end);
        if (line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        visit(line);
        text.remove_prefix(std::min(end + 1, text.size()));
    }
}

/// Goes through the options in their order, as later ones replace earlier ones.
class Reader final {
public:
    explicit Reader(const fs::path& root)
    : m_root(root) {}

    void read(const wxString& text, const int depth = 0) {
        for (const auto& argument : splitCmdline(text)) {
            add(argument, depth);
        }
    }

    [[nodiscard]] auto getResult() -> SourceOptions { return std::move(m_result); }

private:
    void add(const wxString& argument, const int depth) {
        using OutputType = BuildSettings::OutputType;
        using Subsystem = TargetSettings::Subsystem;
        if (!m_option.empty()) {
            const auto option = std::exchange(m_option, {});
            if (option == "-x") {
                m_result.output = argument;
            } else if (option == "-b") {
                m_result.files.push_back(argument);
            } else if (option == "-s") {
                m_result.subsystem = argument == "gui" ? std::optional { Subsystem::Gui } : argument == "console" ? std::optional { Subsystem::Console }
                                                                                                                  : std::nullopt;
            }
        } else if (argument.StartsWith("@")) {
            readFile(argument.Mid(1), depth);
        } else if (!argument.StartsWith("-")) {
            m_result.files.push_back(argument);
        } else if (argument == "-dll" || argument == "-dylib") {
            m_result.type = OutputType::DynamicLibrary;
        } else if (argument == "-lib") {
            m_result.type = OutputType::StaticLibrary;
        } else if (takesValue(argument)) {
            m_option = argument;
        }
    }

    void readFile(const wxString& name, const int depth) {
        std::ifstream file(m_root / toFsPath(name), std::ios::binary);
        if (depth >= kMaxDepth || !file) {
            return; // fbc says it
        }
        const std::string text(std::istreambuf_iterator<char>(file), {});
        forEachLine(text, [&](const std::string_view line) { read(decode(line), depth + 1); });
    }

    const fs::path& m_root;
    SourceOptions m_result;
    wxString m_option; ///< The one that waits for its value.
};
} // namespace

auto fbide::parseSourceOptions(const std::string_view text, const fs::path& root) -> SourceOptions {
    Reader reader(root);
    wxString all;
    forEachLine(text, [&](std::string_view line) {
        if (line.starts_with(kDirective) && line.size() > kDirective.size() && line.ends_with('"')) {
            line.remove_prefix(kDirective.size());
            line.remove_suffix(1);
            const auto options = decode(line);
            reader.read(options);
            all += (all.empty() ? "" : " ") + options;
        }
    });
    auto result = reader.getResult();
    result.text = std::move(all);
    return result;
}

auto fbide::mentionsCmdline(const std::string_view source) -> bool {
    constexpr std::string_view word = "cmdline";
    return !std::ranges::search(source, word, [](const char lhs, const char rhs) { return (lhs | 0x20) == rhs; }).empty();
}

auto fbide::splitCmdline(const wxString& text) -> std::vector<wxString> {
    std::vector<wxString> arguments;
    wxString argument;
    wxUniChar quote = '\0';
    const auto flush = [&] {
        if (argument.length() >= 2 && (argument[0] == '"' || argument[0] == '\'') && argument.Last() == argument[0]) {
            argument = argument.Mid(1, argument.length() - 2);
        }
        if (!argument.empty()) {
            arguments.push_back(std::exchange(argument, {}));
        }
    };
    for (const wxUniChar ch : text) {
        if (ch == ' ' && quote == '\0') {
            flush();
            continue;
        }
        if (ch == quote) {
            quote = '\0';
        } else if (quote == '\0' && (ch == '"' || ch == '\'')) {
            quote = ch;
        }
        argument += ch;
    }
    flush();
    return arguments;
}

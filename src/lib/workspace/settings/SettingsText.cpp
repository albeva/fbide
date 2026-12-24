//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "SettingsText.hpp"
#include "compiler/CompileCommand.hpp"
#include "utils/PathConversions.hpp"
#include "workspace/BuildSettings.hpp"
using namespace fbide;

namespace {
/// An option with its value.
struct Flag final {
    std::vector<wxString> tokens;
    std::optional<std::size_t> known; ///< Its index in `kKnownFlags`.
};

auto readFlags(const wxString& text) -> std::vector<Flag> {
    std::vector<Flag> flags;
    const auto tokens = CompileCommand::tokenizeTemplate(text);
    for (auto it = tokens.begin(); it != tokens.end(); ++it) {
        Flag flag { .tokens = { *it }, .known = std::nullopt };
        if (takesValue(*it) && std::next(it) != tokens.end()) {
            flag.tokens.push_back(*++it);
        }
        const auto written = CompileCommand::joinTokens(flag.tokens);
        const auto known = std::ranges::find_if(kKnownFlags, [&](const KnownFlag& candidate) { return written == candidate.flag; });
        if (known != kKnownFlags.end()) {
            flag.known = static_cast<std::size_t>(known - kKnownFlags.begin());
        }
        flags.push_back(std::move(flag));
    }
    return flags;
}

void append(wxString& text, const wxString& more) {
    if (!more.empty()) {
        text += (text.empty() ? "" : " ") + more;
    }
}
} // namespace

void FlagView::tick(const std::size_t index, const bool on) {
    const auto group = kKnownFlags.at(index).group;
    if (on && group != KnownFlag::Group::None) {
        for (std::size_t other = 0; other < kKnownFlags.size(); other++) {
            ticked.at(other) = ticked.at(other) && kKnownFlags.at(other).group != group;
        }
    }
    ticked.at(index) = on;
}

void FlagView::setOthers(const wxString& text) {
    others.clear();
    for (const auto& flag : readFlags(text)) {
        if (flag.known) {
            tick(*flag.known, true);
        } else {
            append(others, CompileCommand::joinTokens(flag.tokens));
        }
    }
}

auto fbide::splitFlags(const wxString& flags) -> FlagView {
    FlagView view;
    for (const auto& flag : readFlags(flags)) {
        if (flag.known) {
            view.ticked.at(*flag.known) = true; // two of a group are shown as they are
        } else {
            append(view.others, CompileCommand::joinTokens(flag.tokens));
        }
    }
    return view;
}

auto fbide::joinFlags(const wxString& flags, const FlagView& view) -> wxString {
    const auto before = splitFlags(flags);
    if (view == before) {
        return flags;
    }
    wxString result;
    auto edited = view.others != before.others ? view.others : wxString {};
    for (const auto& flag : readFlags(flags)) {
        if (flag.known ? view.ticked.at(*flag.known) : view.others == before.others) {
            append(result, CompileCommand::joinTokens(flag.tokens));
        } else if (!flag.known) {
            append(result, std::exchange(edited, wxString {}));
        }
    }
    append(result, edited);
    for (std::size_t index = 0; index < kKnownFlags.size(); index++) {
        if (view.ticked.at(index) && !before.ticked.at(index)) {
            append(result, kKnownFlags.at(index).flag);
        }
    }
    return result;
}

auto fbide::joinLines(const std::vector<wxString>& items) -> wxString {
    wxString text;
    for (const auto& item : items) {
        text += (text.empty() ? "" : "\n") + item;
    }
    return text;
}

auto fbide::splitLines(const wxString& text) -> std::vector<wxString> {
    std::vector<wxString> items;
    for (auto line : wxSplit(text, '\n', '\0')) {
        if (!line.Trim().Trim(false).empty()) {
            items.push_back(line);
        }
    }
    return items;
}

auto fbide::cleanFolder(const wxString& text) -> wxString {
    auto folder = text.Strip(wxString::both);
    if (folder.length() > 1 && folder.StartsWith("\"") && folder.EndsWith("\"")) {
        folder = folder.Mid(1, folder.length() - 2);
    }
    return wxString::FromUTF8(toUtf8(toFsPath(folder)));
}

auto fbide::relativeFolder(const std::filesystem::path& root, const std::filesystem::path& folder) -> wxString {
    // Unlike std::filesystem this ignores case where file names do.
    auto name = wxFileName::DirName(toWxString(folder));
    name.MakeRelativeTo(toWxString(root));
    const auto path = name.GetPath();
    return path.empty() ? wxString(".") : cleanFolder(path);
}

auto fbide::isValidOutputName(wxString name) -> bool {
    for (const auto* tag : { "<$target>", "<$profile>", "<$name>" }) {
        name.Replace(tag, "x");
    }
    // The project may be built on another system, so the rules of Windows count.
    return name.find_first_of("\\/:*?\"<>|") == wxString::npos && !name.EndsWith(".") && !name.EndsWith(" ")
        && std::none_of(name.begin(), name.end(), [](const wxUniChar ch) { return ch < ' '; });
}

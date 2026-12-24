//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "BuildFlags.hpp"
#include "compiler/CompileCommand.hpp"
#include "config/Value.hpp"

using namespace fbide;

namespace {
/// An option with its value.
struct Flag final {
    wxString text;                    ///< As on the command line.
    std::optional<std::size_t> known; ///< Its index in `kKnownFlags`.
};

auto readFlags(const wxString& text) -> std::vector<Flag> {
    std::vector<Flag> flags;
    const auto tokens = CompileCommand::tokenizeTemplate(text);
    for (auto it = tokens.begin(); it != tokens.end(); ++it) {
        std::vector<wxString> option { *it };
        if (takesValue(*it) && std::next(it) != tokens.end()) {
            option.push_back(*++it);
        }
        Flag flag { .text = CompileCommand::joinTokens(option), .known = std::nullopt };
        const auto known = std::ranges::find_if(kKnownFlags, [&](const KnownFlag& candidate) { return flag.text == candidate.flag; });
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

/// Untick the flags that the one at `index` excludes.
void untickOthersOfGroup(FlagView& view, const std::size_t index) {
    const auto group = kKnownFlags.at(index).group;
    if (group == KnownFlag::Group::None) {
        return;
    }
    for (std::size_t other = 0; other < kKnownFlags.size(); other++) {
        if (other != index && kKnownFlags.at(other).group == group) {
            view.ticked.at(other) = false;
        }
    }
}
} // namespace

auto fbide::splitFlags(const wxString& flags) -> FlagView {
    FlagView view;
    for (const auto& flag : readFlags(flags)) {
        if (flag.known) {
            view.ticked.at(*flag.known) = true; // two of a group are shown as they are
        } else {
            append(view.others, flag.text);
        }
    }
    return view;
}

auto fbide::joinFlags(const wxString& flags, const FlagView& view) -> wxString {
    const auto before = splitFlags(flags);
    if (view == before) {
        return flags;
    }
    // An option without its value would take the next flag as that. So it has to be the last.
    const auto others = readFlags(view.others);
    const bool isLast = !others.empty() && takesValue(others.back().text);
    const bool isSame = view.others == before.others && !isLast;
    auto edited = isSame ? wxString {} : view.others;
    wxString result;
    for (const auto& flag : readFlags(flags)) {
        if (flag.known ? view.ticked.at(*flag.known) : isSame) {
            append(result, flag.text);
        } else if (!flag.known && !isLast) {
            append(result, std::exchange(edited, wxString {}));
        }
    }
    for (std::size_t index = 0; index < kKnownFlags.size(); index++) {
        if (view.ticked.at(index) && !before.ticked.at(index)) {
            append(result, kKnownFlags.at(index).flag);
        }
    }
    append(result, edited);
    return result;
}

void fbide::changeFlag(wxString& flags, const std::size_t index, const bool on) {
    auto view = splitFlags(flags);
    if (on) {
        untickOthersOfGroup(view, index);
    }
    view.ticked.at(index) = on;
    flags = joinFlags(flags, view);
}

void fbide::changeOtherFlags(wxString& flags, const wxString& text) {
    for (const auto& flag : readFlags(text)) {
        if (flag.known) {
            changeFlag(flags, *flag.known, true);
        }
    }
    auto view = splitFlags(flags);
    view.others = splitFlags(text).others;
    flags = joinFlags(flags, view);
}

auto fbide::takesValue(const wxString& option) -> bool {
    static constexpr std::array options {
        "-a", "-arch", "-asm", "-b", "-buildprefix", "-d", "-entry", "-forcelang", "-fpmode", "-fpu", "-gen", "-i",
        "-include", "-l", "-lang", "-m", "-map", "-maxerr", "-nolib", "-o", "-O", "-p", "-prefix", "-print", "-profgen", "-s",
        "-sysroot", "-t", "-target", "-title", "-vec", "-w", "-Wa", "-Wc", "-Wl", "-x", "-z"
    };
    return std::ranges::any_of(options, [&option](const char* other) { return option == other; });
}

auto fbide::findRefusedFlag(const wxString& flags) -> std::optional<RefusedFlag> {
    static const std::unordered_map<wxString, const char*> refused {
        { "-c", "setByFbide" },
        { "-o", "setByFbide" },
        { "-x", "setByFbide" },
        { "-m", "setByFbide" },
        { "-a", "setByFbide" },
        { "-b", "setByFbide" },
        { "-lib", "setByFbide" },
        { "-dll", "setByFbide" },
        { "-dylib", "setByFbide" },
        { "-r", "noProgram" },
        { "-rr", "noProgram" },
        { "-pp", "noProgram" },
        { "-print", "noProgram" },
        { "-prefix", "configuration" },
        { "-target", "configuration" },
    };

    const auto tokens = CompileCommand::tokenizeTemplate(flags);
    for (auto it = tokens.begin(); it != tokens.end(); ++it) {
        if (it->StartsWith("@")) {
            return RefusedFlag { .flag = *it, .reason = "file" };
        }
        if (const auto found = refused.find(*it); found != refused.end()) {
            return RefusedFlag { .flag = *it, .reason = found->second };
        }
        // It would be compiled first, and so take the place of the main file.
        if (it->Lower().EndsWith(".bas")) {
            return RefusedFlag { .flag = *it, .reason = "source" };
        }
        if (takesValue(*it) && ++it == tokens.end()) { // the value can be anything
            return RefusedFlag { .flag = tokens.back(), .reason = "noValue" };
        }
    }
    return std::nullopt;
}

auto fbide::describeRefusedFlag(const wxString& flags, const Value& locale) -> wxString {
    const auto refused = findRefusedFlag(flags);
    if (!refused) {
        return {};
    }
    const auto& texts = locale.at("project.build.refused");
    return wxString::Format(texts.get_or("message", ""), refused->flag) + " " + texts.get_or(refused->reason, "");
}

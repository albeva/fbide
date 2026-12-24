//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "SettingsText.hpp"
#include "app/Context.hpp"
#include "utils/PathConversions.hpp"
#include "workspace/Project.hpp"
using namespace fbide;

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

auto fbide::relativeFile(const std::filesystem::path& root, const std::filesystem::path& file) -> wxString {
    wxFileName name(toWxString(file));
    name.MakeRelativeTo(toWxString(root));
    return cleanFolder(name.GetFullPath());
}

auto fbide::isValidFileName(const wxString& name) -> bool {
    // The project may be built on another system, so the rules of Windows count.
    return !name.empty() && name.find_first_of("\\/:*?\"<>|") == wxString::npos && !name.EndsWith(".") && !name.EndsWith(" ")
        && std::none_of(name.begin(), name.end(), [](const wxUniChar ch) { return ch < ' '; });
}

auto fbide::isValidOutputName(wxString name) -> bool {
    for (const auto* tag : { "<$target>", "<$system>", "<$name>" }) {
        name.Replace(tag, "x");
    }
    return name.empty() || isValidFileName(name);
}

auto fbide::describeSourceOptions(const Context& ctx, const Project& project) -> wxString {
    const auto& text = project.getKnownSourceOptions().text;
    const auto* main = text.empty() ? nullptr : project.getChosenMainFile();
    if (main == nullptr && !text.empty()) {
        main = project.getMainFile(project.getMainFileChoices());
    }
    return main != nullptr ? wxString::Format(ctx.tr("project.settings.cmdlineFound"), toWxString(main->path.filename()), text) : wxString {};
}

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ProjectTemplate.hpp"
#include <wx/sstream.h>
#include "compiler/CompileCommand.hpp"
#include "config/ConfigManager.hpp"
#include "utils/PathConversions.hpp"
#include "workspace/ProjectFile.hpp"
using namespace fbide;

namespace {
constexpr auto kFileName = "template.ini";
constexpr std::array kAllMethods {
    BuildSettings::Method::Steps, BuildSettings::Method::OneCall, BuildSettings::Method::MainFile, BuildSettings::Method::Makefile
};

/// What follows `parent` in the names of the sections, in the order of the file. wxFileConfig sorts them.
auto sectionNames(const wxString& text, const wxString& parent) -> std::vector<wxString> {
    std::vector<wxString> names;
    for (auto& line : wxSplit(text, '\n', '\0')) {
        wxString name;
        if (line.Trim().Trim(false).StartsWith("[" + parent + "/", &name) && name.EndsWith("]", &name) && !name.empty()
            && std::ranges::find(names, name) == names.end()) {
            names.push_back(name);
        }
    }
    return names;
}

auto readOption(const wxFileConfig& cfg, const wxString& key) -> ProjectTemplate::Option {
    using Type = ProjectTemplate::Option::Type;
    const auto read = [&](const char* name) { return cfg.Read("/options/" + key + "/" + name, wxEmptyString); };
    const auto type = read("type");
    ProjectTemplate::Option option {
        .key = key,
        .label = read("label"),
        .value = read("value"),
        .choices = CompileCommand::tokenizeTemplate(read("choices")),
        .isRequired = read("required") == "yes",
    };
    if (type == "folder") {
        option.type = Type::Folder;
    } else if (type == "choice" && !option.choices.empty()) {
        option.type = Type::Choice;
        if (std::ranges::find(option.choices, option.value) == option.choices.end()) {
            option.value = option.choices.front();
        }
    }
    if (option.label.empty()) {
        option.label = key;
    }
    return option;
}
} // namespace

auto ProjectTemplate::load(const std::filesystem::path& folder) -> std::optional<ProjectTemplate> {
    const auto text = ProjectFile::readText(folder / kFileName);
    if (!text) {
        return std::nullopt;
    }
    wxStringInputStream in(*text);
    wxFileConfig cfg(in, wxConvUTF8);
    cfg.SetExpandEnvVars(false);

    ProjectTemplate result {
        .folder = folder,
        .id = toWxString(folder.filename()),
        .name = cfg.Read("/template/name", toWxString(folder.filename())),
        .order = static_cast<int>(cfg.ReadLong("/template/order", 1000)),
        .mainFile = cfg.Read("/build/main", wxEmptyString),
    };
    for (const auto& name : CompileCommand::tokenizeTemplate(cfg.Read("/build/methods", wxEmptyString))) {
        if (const auto method = ProjectFile::parseMethod(name)) {
            result.methods.push_back(*method);
        }
    }
    if (result.methods.empty()) {
        result.methods.assign(kAllMethods.begin(), kAllMethods.end());
    }
    for (const auto& key : sectionNames(*text, "options")) {
        result.options.push_back(readOption(cfg, key));
    }

    result.settings = makeNewProjectSettings();
    result.settings.method = result.methods.front();
    ProjectFile::readBuildSettings(cfg, result.settings);
    if (const auto names = sectionNames(*text, "targets"); !names.empty()) {
        result.settings.targets.clear();
        for (const auto& name : names) {
            const auto id = result.settings.makeTargetId();
            result.settings.targets.push_back({ .id = id, .name = name, .settings = ProjectFile::readTargetSettings(cfg, "/targets/" + name) });
        }
    }
    return result;
}

auto ProjectTemplate::loadAll(const ConfigManager& config) -> std::vector<ProjectTemplate> {
    std::vector<ProjectTemplate> templates;
    for (const auto& folder : config.getTemplateFolders()) {
        if (auto loaded = load(folder)) {
            templates.push_back(std::move(*loaded));
        }
    }
    std::ranges::sort(templates, [](const ProjectTemplate& left, const ProjectTemplate& right) {
        return left.order != right.order ? left.order < right.order : left.id.CmpNoCase(right.id) < 0;
    });
    return templates;
}

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "BuildSettings.hpp"
#include "compiler/CompileCommand.hpp"

using namespace fbide;

namespace {
/// Every text in the settings except the flags for fbc, as each of those is looked at by itself.
constexpr std::array kTexts {
    &TargetSettings::name, &TargetSettings::output, &TargetSettings::linkerFlags, &TargetSettings::assemblerFlags,
    &TargetSettings::cFlags, &TargetSettings::before, &TargetSettings::after, &TargetSettings::runDir,
    &TargetSettings::makefile, &TargetSettings::makeBuild, &TargetSettings::makeRun, &TargetSettings::makeClean
};
constexpr std::array kLists {
    &TargetSettings::defines, &TargetSettings::includes, &TargetSettings::libraries,
    &TargetSettings::libraryPaths, &TargetSettings::publicIncludes, &TargetSettings::publicDefines, &TargetSettings::makeArguments
};
} // namespace

auto BuildSettings::getTarget(const BuildTarget::Id id) const -> const BuildTarget& {
    const auto it = std::ranges::find(targets, id, &BuildTarget::id);
    return it != targets.end() ? *it : targets.front();
}

auto BuildSettings::findTargetId(const wxString& name) const -> BuildTarget::Id {
    const auto it = std::ranges::find_if(targets, [&name](const BuildTarget& target) { return target.name.IsSameAs(name, false); });
    return it != targets.end() ? it->id : BuildTarget::Id {};
}

void BuildSettings::addDependency(const wxString& path) {
    BuildDependency added { .id = BuildDependency::Id::generate(), .path = path };
    // The ids are keys in an INI file, where case doesn't count.
    while (std::ranges::any_of(dependencies, [&](const BuildDependency& other) { return EqualIgnoringCase {}(other.id, added.id); })) {
        added.id = BuildDependency::Id::generate();
    }
    dependencies.push_back(std::move(added));
}

void BuildSettings::sortDependencies() {
    std::ranges::sort(dependencies, {}, &BuildDependency::path);
}

auto BuildSettings::makeTargetId() const -> BuildTarget::Id {
    while (true) {
        const auto id = BuildTarget::Id::generate();
        // Ids are names of folders and keys in INI files, where case doesn't count.
        const bool taken = std::ranges::any_of(targets, [id](const BuildTarget& target) { return EqualIgnoringCase {}(target.id, id); });
        if (!taken) {
            return id;
        }
    }
}

auto fbide::makeNewProjectSettings() -> BuildSettings {
    BuildSettings settings;
    settings.targets.clear();
    settings.targets.push_back({ .id = settings.makeTargetId(), .name = "Debug", .settings = { .flags = "-g -exx" } });
    settings.targets.push_back({ .id = settings.makeTargetId(), .name = "Release", .settings = { .flags = "-O 2" } });
    return settings;
}

void fbide::changeTexts(TargetSettings& settings, const std::function<void(wxString&)>& change) {
    for (const auto text : kTexts) {
        change(settings.*text);
    }
    for (const auto list : kLists) {
        std::ranges::for_each(settings.*list, change);
    }
    // One by one, as what is put in may have a space.
    auto flags = CompileCommand::tokenizeTemplate(settings.flags);
    std::ranges::for_each(flags, change);
    settings.flags = CompileCommand::joinTokens(flags);
}

auto fbide::resolveSettings(const BuildTarget& target, const wxString& system, const wxString& defaultName) -> TargetSettings {
    auto result = target.settings;
    auto name = defaultName; // also what `<$name>` means within the name
    const auto replaceTags = [&](wxString& text) {
        text.Replace("<$target>", target.name);
        text.Replace("<$system>", system);
        text.Replace("<$name>", name);
    };
    replaceTags(result.name);
    if (result.name.empty()) {
        result.name = defaultName;
    }
    name = result.name;
    changeTexts(result, replaceTags);
    return result;
}

auto fbide::makeArguments(const TargetSettings& settings, const FbcSystem::Family family) -> std::vector<wxString> {
    // fbc wants the option and its value as two arguments.
    std::vector<wxString> arguments;
    const auto add = [&arguments](const char* option, const wxString& value) {
        arguments.emplace_back(option);
        arguments.push_back(value);
    };
    const auto addEach = [&add](const char* option, const std::vector<wxString>& values) {
        for (const auto& value : values) {
            add(option, value);
        }
    };
    const auto addText = [&add](const char* option, const wxString& value) {
        if (!value.empty()) {
            add(option, value);
        }
    };
    if (family == FbcSystem::Family::Windows && settings.subsystem) {
        add("-s", *settings.subsystem == TargetSettings::Subsystem::Gui ? "gui" : "console");
    }
    addEach("-d", settings.defines);
    addEach("-i", settings.includes);
    addEach("-l", settings.libraries);
    addEach("-p", settings.libraryPaths);
    // These may have several options, separated by commas or spaces.
    addText("-Wl", settings.linkerFlags);
    addText("-Wa", settings.assemblerFlags);
    addText("-Wc", settings.cFlags);
    std::ranges::move(CompileCommand::tokenizeTemplate(settings.flags), std::back_inserter(arguments));
    return arguments;
}

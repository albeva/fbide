//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "BuildSettings.hpp"
#include "BuildFlags.hpp"
#include "compiler/CompileCommand.hpp"

using namespace fbide;

namespace {
/// A target has its own, or that of *Default*. The flags for fbc have their own rules.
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

auto BuildSettings::findTarget(const BuildTarget::Id id) const -> const BuildTarget* {
    const auto it = std::ranges::find(targets, id, &BuildTarget::id);
    return it != targets.end() ? &*it : nullptr;
}

auto BuildSettings::findTargetId(const wxString& name) const -> BuildTarget::Id {
    const auto it = std::ranges::find_if(targets, [&name](const BuildTarget& target) { return target.name.IsSameAs(name, false); });
    return it != targets.end() ? it->id : BuildTarget::Id {};
}

void BuildSettings::sortDependencies() {
    std::ranges::sort(dependencies, {}, &BuildDependency::path);
}

auto BuildSettings::makeTargetId() const -> BuildTarget::Id {
    while (true) {
        const auto id = BuildTarget::Id::generate();
        // Ids are names of folders and keys in INI files, where case doesn't count.
        const bool taken = std::ranges::any_of(targets, [id](const BuildTarget& target) { return EqualIgnoringCase {}(target.id, id); });
        if (!taken && !id.string().IsSameAs(kDefaultTargetKey, false)) {
            return id;
        }
    }
}

auto fbide::makeNewProjectSettings() -> BuildSettings {
    BuildSettings settings;
    settings.targets.push_back({ .id = settings.makeTargetId(), .name = "Debug", .settings = { .flags = "-g -exx" } });
    settings.targets.push_back({ .id = settings.makeTargetId(), .name = "Release", .settings = { .flags = "-O 2" } });
    return settings;
}

auto fbide::combineSettings(const TargetSettings& defaults, const TargetSettings& own) -> TargetSettings {
    auto result = defaults;
    for (const auto text : kTexts) {
        if (!(own.*text).empty()) {
            result.*text = own.*text;
        }
    }
    if (own.subsystem) {
        result.subsystem = own.subsystem;
    }
    result.flags = combineFlags(defaults.flags, own.flags, own.flagsOff);
    result.flagsOff.clear();
    for (const auto list : kLists) {
        if (list == &TargetSettings::defines || list == &TargetSettings::publicDefines) {
            result.*list = inheritedDefines(defaults.*list, own.*list);
        }
        std::ranges::copy(own.*list, std::back_inserter(result.*list));
    }
    return result;
}

auto fbide::inheritedDefines(const std::vector<wxString>& defaults, const std::vector<wxString>& own) -> std::vector<wxString> {
    auto result = defaults;
    std::erase_if(result, [&own](const wxString& define) {
        return std::ranges::any_of(own, [name = define.BeforeFirst('=')](const wxString& other) {
            return other.BeforeFirst('=').IsSameAs(name, false);
        });
    });
    return result;
}

auto fbide::resolveSettings(
    const BuildSettings& settings, const BuildTarget::Id target, const wxString& system, const wxString& defaultName
) -> TargetSettings {
    const auto* chosen = settings.findTarget(target);
    auto result = combineSettings(settings.defaults, chosen != nullptr ? chosen->settings : TargetSettings {});

    auto name = defaultName; // also what `<$name>` means within the name
    const auto replaceTags = [&](wxString& text) {
        text.Replace("<$target>", chosen != nullptr ? chosen->name : wxString(kDefaultTargetName));
        text.Replace("<$system>", system);
        text.Replace("<$name>", name);
    };
    replaceTags(result.name);
    if (result.name.empty()) {
        result.name = defaultName;
    }
    name = result.name;

    for (const auto text : kTexts) {
        replaceTags(result.*text);
    }
    for (const auto list : kLists) {
        std::ranges::for_each(result.*list, replaceTags);
    }
    // One by one, as the name may have a space.
    auto flags = CompileCommand::tokenizeTemplate(result.flags);
    std::ranges::for_each(flags, replaceTags);
    result.flags = CompileCommand::joinTokens(flags);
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

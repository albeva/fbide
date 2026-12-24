//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "BuildSettings.hpp"
#include "compiler/CompileCommand.hpp"
#include "config/Value.hpp"

using namespace fbide;

namespace {
/// The last one that is set wins.
constexpr std::array kTexts {
    &BuildLayer::name, &BuildLayer::output, &BuildLayer::before, &BuildLayer::after, &BuildLayer::runDir
};
/// Joined with a space.
constexpr std::array kFlags {
    &BuildLayer::flags, &BuildLayer::linkerFlags, &BuildLayer::assemblerFlags, &BuildLayer::cFlags
};
constexpr std::array kLists {
    &BuildLayer::defines, &BuildLayer::includes, &BuildLayer::libraries,
    &BuildLayer::libraryPaths, &BuildLayer::publicIncludes, &BuildLayer::publicDefines
};

/// Append `define`. One with the same name goes, as fbc takes the first of them.
void addDefine(std::vector<wxString>& defines, const wxString& define) {
    std::erase_if(defines, [name = define.BeforeFirst('=')](const wxString& other) {
        return other.BeforeFirst('=').IsSameAs(name, false);
    });
    defines.push_back(define);
}
} // namespace

auto fbide::combineLayers(
    const BuildSettings& settings, const BuildTarget& target, const BuildProfile profile, const wxString& defaultName
) -> BuildLayer {
    BuildLayer result;
    for (const auto* layer : {
             &settings.all,
             &settings.platforms.at(std::to_underlying(target.platform)),
             &settings.profiles.at(std::to_underlying(profile)),
         }) {
        for (const auto text : kTexts) {
            if (!(layer->*text).empty()) {
                result.*text = layer->*text;
            }
        }
        for (const auto flags : kFlags) {
            if (!(layer->*flags).empty()) {
                result.*flags += ((result.*flags).empty() ? "" : " ") + layer->*flags;
            }
        }
        for (const auto list : kLists) {
            for (const auto& value : layer->*list) {
                if (list == &BuildLayer::defines || list == &BuildLayer::publicDefines) {
                    addDefine(result.*list, value);
                } else {
                    (result.*list).push_back(value);
                }
            }
        }
        if (layer->subsystem) {
            result.subsystem = layer->subsystem;
        }
    }

    auto name = defaultName; // also what `<$name>` means within the name
    const auto replaceTags = [&](wxString& text) {
        text.Replace("<$target>", target.name);
        text.Replace("<$profile>", kBuildProfileNames.at(std::to_underlying(profile)));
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
    for (const auto flags : kFlags) {
        if (flags != &BuildLayer::flags) {
            replaceTags(result.*flags);
        }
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

auto fbide::makeArguments(const BuildLayer& layer, const BuildPlatform platform) -> std::vector<wxString> {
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
    if (platform == BuildPlatform::Windows && layer.subsystem) {
        add("-s", *layer.subsystem == BuildLayer::Subsystem::Gui ? "gui" : "console");
    }
    addEach("-d", layer.defines);
    addEach("-i", layer.includes);
    addEach("-l", layer.libraries);
    addEach("-p", layer.libraryPaths);
    // These may have several options, separated by commas or spaces.
    addText("-Wl", layer.linkerFlags);
    addText("-Wa", layer.assemblerFlags);
    addText("-Wc", layer.cFlags);
    std::ranges::move(CompileCommand::tokenizeTemplate(layer.flags), std::back_inserter(arguments));
    return arguments;
}

auto fbide::takesValue(const wxString& option) -> bool {
    static constexpr std::array options {
        "-a", "-arch", "-asm", "-b", "-buildprefix", "-d", "-entry", "-forcelang", "-fpmode", "-fpu", "-gen", "-i",
        "-include", "-l", "-lang", "-m", "-map", "-maxerr", "-nolib", "-o", "-O", "-p", "-prefix", "-print", "-s", "-t",
        "-target", "-title", "-vec", "-w", "-Wa", "-Wc", "-Wl", "-x", "-z"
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
        if (takesValue(*it) && std::next(it) != tokens.end()) {
            ++it; // the value can be anything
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

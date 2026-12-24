//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "SourceQuery.hpp"
#include "AsyncProcess.hpp"
#include "CompilerConfigCatalog.hpp"
#include "config/ConfigManager.hpp"
#include "document/DocumentPath.hpp"
using namespace fbide;

namespace {
/// How much to read of what fbc writes. The directives come before all other code.
constexpr std::size_t kMaxLength = 256 * 1024;

auto readStart(const wxString& path) -> std::string {
    std::ifstream file(toFsPath(path), std::ios::binary);
    std::string text(kMaxLength, '\0');
    file.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<std::size_t>(std::max<std::streamsize>(file.gcount(), 0)));
    return text;
}
} // namespace

SourceQuery::~SourceQuery() {
    if (m_onDone != nullptr) {
        *m_onDone = nullptr;
    }
}

auto SourceQuery::makeCommand(const Project& project, const Project::Node& main, const FbcSystem& system) -> CompileCommand {
    // The source can look at the options, for example with `#if __FB_DEBUG__`. So these are the ones of the
    // build, with the type from the settings, as that from the source isn't known yet.
    std::vector<wxString> arguments;
    if (const auto type = project.getBuildSettings().type; type != BuildSettings::OutputType::Executable) {
        arguments.emplace_back(type == BuildSettings::OutputType::StaticLibrary ? "-lib" : "-dll");
    }
    std::ranges::move(makeArguments(project.getTargetSettings(system), system.family), std::back_inserter(arguments));
    arguments.emplace_back("-pp");
    arguments.push_back(makePathArgument(main.path, project.getRoot()->path));
    return CompileCommand::makeProject(std::move(arguments));
}

void SourceQuery::start(const Project& project, const Project::Node& main, const FbcSystem& system, const ConfigManager& config, Callback onDone) {
    m_onDone = std::make_shared<Callback>(std::move(onDone));
    const wxLogNull quiet; // the build says it when this fails
    const auto output = wxFileName::CreateTempFileName("fbide-cmdline");
    const auto command = makeCommand(project, main, system).build(project.getCompilerConfig(nullptr), config);
    const auto& root = project.getRoot()->path;
    AsyncProcess::exec(command + " -o \"" + output + "\"", toWxString(root), true, [onDone = m_onDone, output, root](const ProcessResult& /*result*/) {
        const auto text = readStart(output);
        const wxLogNull noError;
        wxRemoveFile(output);
        if (*onDone) {
            const auto done = std::move(*onDone); // it may destroy the query
            *onDone = nullptr;
            done(parseSourceOptions(text, root));
        }
    });
}

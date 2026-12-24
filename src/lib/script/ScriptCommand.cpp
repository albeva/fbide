//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ScriptCommand.hpp"
#include "ArchiveLibrary.hpp"
#include "app/Context.hpp"
#include "config/ConfigManager.hpp"
#include "document/DocumentIO.hpp"
#include "script/library/Library.hpp"
#include "utils/ConsoleOutput.hpp"
#include "utils/PathConversions.hpp"
using namespace fbide;

ScriptCommand::ScriptCommand(Context& ctx, Options options)
: m_ctx(ctx)
, m_options(std::move(options)) {}

auto ScriptCommand::run() const -> int {
    const auto loaded = DocumentIO::load(toFsPath(m_options.file), defaultEncoding(), EolMode::LF);
    if (!loaded.has_value()) {
        ConsoleOutput::writeError(wxString::Format("fbide: cannot open '%s'", m_options.file));
        return EXIT_FAILURE;
    }

    const auto report = [](const script::Diagnostic& diagnostic) { ConsoleOutput::writeError(wxString::FromUTF8(toText(diagnostic))); };
    const auto text = loaded->text.utf8_string();
    const auto script = script::Script::compile({ .text = text, .origin = m_options.file.utf8_string() }, makeEnvironment());
    if (!script) {
        std::ranges::for_each(script.error(), report);
        return EXIT_FAILURE;
    }
    if (m_options.checkOnly) {
        return EXIT_SUCCESS;
    }

    const auto result = script->run({ .print = [](const std::string_view output) { ConsoleOutput::writeRaw(output); } });
    if (result.error) {
        report(*result.error);
    }
    return result.exitCode;
}

auto ScriptCommand::makeEnvironment() const -> std::shared_ptr<const script::Environment> {
    auto environment = std::make_shared<script::Environment>();
    script::addCoreLibrary(*environment);
    script::addFileLibrary(*environment);
    script::addProcessLibrary(*environment);
    addArchiveLibrary(*environment);

    std::vector arguments { m_options.file.utf8_string() };
    for (const auto& argument : m_options.arguments) {
        arguments.push_back(argument.utf8_string());
    }
    std::string all;
    for (const auto& argument : arguments | std::views::drop(1)) {
        all += (all.empty() ? "" : " ") + argument;
    }
    environment->function("Command", { { "index", -1 } }, [arguments = std::move(arguments), all = std::move(all)](const std::int64_t index) {
        if (index == -1) {
            return all;
        }
        return index < 0 || index >= static_cast<std::int64_t>(arguments.size()) ? std::string {} : arguments[static_cast<std::size_t>(index)];
    });
    return environment;
}

auto ScriptCommand::defaultEncoding() const -> TextEncoding {
    const auto key = m_ctx.getConfigManager().config().at("editor").get_or("encoding", "UTF-8");
    return TextEncoding::parse(key.ToStdString()).value_or(TextEncoding::UTF8);
}

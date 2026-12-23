//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include <gtest/gtest.h>
#include "script/Environment.hpp"
#include "script/Script.hpp"
#include "script/library/Library.hpp"

/// Helpers for tests that check or run whole scripts.
namespace fbide::script::test {

/// The library, and whatever `extend` adds.
[[nodiscard]] inline auto makeEnvironment(const std::function<void(Environment&)>& extend = {}) -> std::shared_ptr<const Environment> {
    auto environment = std::make_shared<Environment>();
    addCoreLibrary(*environment);
    addFileLibrary(*environment);
    addProcessLibrary(*environment);
    if (extend) {
        extend(*environment);
    }
    return environment;
}

struct Outcome {
    std::string output; ///< What the script printed, then "error: ..." if it failed.
    RunResult result;
};

[[nodiscard]] inline auto describeErrors(const std::vector<Diagnostic>& errors) -> std::string {
    std::string text;
    for (const auto& error : errors) {
        text += std::to_string(error.position.line) + "," + std::to_string(error.position.column) + ": " + error.message + "\n";
    }
    return text;
}

[[nodiscard]] inline auto runScript(const std::string_view source, std::shared_ptr<const Environment> environment = makeEnvironment(), RunOptions options = {}) -> Outcome {
    Outcome outcome;
    const auto script = Script::compile({ .text = source, .origin = "test" }, std::move(environment));
    if (!script) {
        outcome.output = describeErrors(script.error());
        outcome.result.exitCode = -1;
        return outcome;
    }
    options.print = [&](const std::string_view text) { outcome.output += text; };
    outcome.result = script->run(options);
    if (outcome.result.error) {
        const auto& position = outcome.result.error->position;
        outcome.output += "error " + std::to_string(position.line) + ": " + outcome.result.error->message + "\n";
    }
    return outcome;
}

/// Output of a script.
[[nodiscard]] inline auto run(const std::string_view source, std::shared_ptr<const Environment> environment = makeEnvironment()) -> std::string {
    return runScript(source, std::move(environment)).output;
}

/// Errors of a script as "line,column: message" lines. Empty when it is correct.
[[nodiscard]] inline auto check(const std::string_view source, std::shared_ptr<const Environment> environment = makeEnvironment()) -> std::string {
    const auto script = Script::compile({ .text = source, .origin = "test" }, std::move(environment));
    return script ? std::string {} : describeErrors(script.error());
}

/// Codes of the errors of a script.
[[nodiscard]] inline auto codes(const std::string_view source, std::shared_ptr<const Environment> environment = makeEnvironment()) -> std::vector<ErrorCode> {
    std::vector<ErrorCode> result;
    if (const auto script = Script::compile({ .text = source, .origin = "test" }, std::move(environment)); !script) {
        for (const auto& error : script.error()) {
            result.push_back(error.code);
        }
    }
    return result;
}

} // namespace fbide::script::test

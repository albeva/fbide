//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Script.hpp"
#include "script/BytecodeFile.hpp"
#include "script/Bytes.hpp"
#include "script/Checker.hpp"
#include "script/Generator.hpp"
#include "script/Lexer.hpp"
#include "script/Machine.hpp"
#include "script/Parser.hpp"
using namespace fbide::script;

Script::Script(std::shared_ptr<const Environment> environment, std::unique_ptr<const Bytecode> bytecode, const std::uint64_t sourceHash)
: m_environment(std::move(environment))
, m_bytecode(std::move(bytecode))
, m_sourceHash(sourceHash) {}

Script::Script(Script&&) noexcept = default;
auto Script::operator=(Script&&) noexcept -> Script& = default;
Script::~Script() = default;

auto Script::compile(const std::string_view source, std::shared_ptr<const Environment> environment) -> std::expected<Script, std::vector<Diagnostic>> {
    std::vector<Diagnostic> diagnostics;
    auto tokens = Lexer { source, diagnostics }.tokenize();
    auto program = Parser { std::move(tokens), diagnostics }.parse();
    Checker { program, *environment, diagnostics }.check();
    if (!diagnostics.empty()) {
        std::ranges::stable_sort(diagnostics, {}, &Diagnostic::position);
        return std::unexpected(std::move(diagnostics));
    }
    return Script { std::move(environment), std::make_unique<const Bytecode>(Generator { program }.generate()), hashOf(source) };
}

auto Script::load(const std::string_view bytes, const std::string_view source, std::shared_ptr<const Environment> environment) -> std::expected<Script, LoadError> {
    const auto sourceHash = hashOf(source);
    auto bytecode = loadBytecode(bytes, sourceHash, *environment);
    if (!bytecode) {
        return std::unexpected(bytecode.error());
    }
    return Script { std::move(environment), std::make_unique<const Bytecode>(*std::move(bytecode)), sourceHash };
}

auto Script::save() const -> std::string {
    return saveBytecode(*m_bytecode, m_sourceHash, *m_environment);
}

auto Script::run(const RunOptions& options) const -> RunResult {
    return Machine { *m_bytecode, options }.run();
}

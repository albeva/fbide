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
#include "script/InstanceState.hpp"
#include "script/Lexer.hpp"
#include "script/Parser.hpp"
using namespace fbide::script;

namespace {

/// What the parts that find errors don't care about.
void complete(Diagnostic& diagnostic, const std::string& origin) {
    diagnostic.origin = origin;
    diagnostic.message = toValidUtf8(std::move(diagnostic.message));
}

} // namespace

Script::Script(std::shared_ptr<const Environment> environment, std::shared_ptr<const Bytecode> bytecode, const std::uint64_t sourceHash, std::string origin)
: m_environment(std::move(environment))
, m_bytecode(std::move(bytecode))
, m_sourceHash(sourceHash)
, m_origin(std::move(origin)) {}

Script::Script(Script&&) noexcept = default;
auto Script::operator=(Script&&) noexcept -> Script& = default;
Script::~Script() = default;

auto Script::compile(const Source& source, std::shared_ptr<const Environment> environment) -> std::expected<Script, std::vector<Diagnostic>> try {
    std::vector<Diagnostic> diagnostics;
    auto tokens = Lexer { source.text, diagnostics }.tokenize();
    auto program = Parser { std::move(tokens), diagnostics }.parse();
    Checker { program, *environment, diagnostics }.check();
    if (!diagnostics.empty()) {
        std::ranges::stable_sort(diagnostics, {}, &Diagnostic::position);
        std::ranges::for_each(diagnostics, [&](Diagnostic& diagnostic) { complete(diagnostic, source.origin); });
        return std::unexpected(std::move(diagnostics));
    }
    return Script { std::move(environment), std::make_shared<const Bytecode>(Generator { program }.generate()), hashOf(source.text), source.origin };
} catch (const std::bad_alloc&) {
    return std::unexpected(std::vector { Diagnostic { .code = ErrorCode::OutOfMemory, .position = {}, .message = "Out of memory", .origin = source.origin } });
}

auto Script::load(const std::string_view bytes, const Source& source, std::shared_ptr<const Environment> environment) -> std::expected<Script, LoadError> {
    const auto sourceHash = hashOf(source.text);
    auto bytecode = loadBytecode(bytes, sourceHash, *environment);
    if (!bytecode) {
        return std::unexpected(bytecode.error());
    }
    return Script { std::move(environment), std::make_shared<const Bytecode>(*std::move(bytecode)), sourceHash, source.origin };
}

auto Script::save() const -> std::string {
    return saveBytecode(*m_bytecode, m_sourceHash, *m_environment);
}

auto Script::run(const RunOptions& options) const -> RunResult {
    auto instance = start(options);
    auto result = instance.run();
    return instance.isLoaded() ? instance.finish() : result;
}

auto Script::start(const RunOptions& options) const -> Instance {
    return Instance { std::make_unique<Instance::State>(m_environment, m_bytecode, m_origin, options) };
}

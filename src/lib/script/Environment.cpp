//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Environment.hpp"
#include <stdexcept>
#include "script/Bytes.hpp"
#include "script/Columns.hpp"
#include "script/Operators.hpp"
#include "script/Paths.hpp"
#include "script/Token.hpp"
using namespace fbide::script;

namespace {

[[noreturn]] void misuse(const std::string& name, const std::string_view problem) {
    throw std::invalid_argument(quote(name) + ": " + std::string { problem });
}

auto isValidName(const std::string_view name) -> bool {
    return !name.empty() && isNameStart(name.front()) && std::ranges::all_of(name, isNameCharacter);
}

/// Statements that the parser turns into calls.
constexpr std::array<std::string_view, 11> kStatements { "Open", "Open Pipe", "Close", "Print #", "Write #", "Input #", "Line Input #", "Get", "Put", "Seek #", "Err =" };

auto haveSameTypes(const Signature& left, const Signature& right) -> bool {
    return std::ranges::equal(left.parameters, right.parameters, {}, &Parameter::type, &Parameter::type);
}

/// Hosts have no records, so this is all of a type.
void addTo(ByteWriter& writer, const Type& type) {
    writer.byte(static_cast<std::uint8_t>(type.base));
    writer.byte(type.isArray ? 1 : 0);
}

void addTo(ByteWriter& writer, const HostVariable& variable) {
    addTo(writer, variable.type);
    writer.byte(variable.set ? 1 : 0);
}

void addTo(ByteWriter& writer, const std::vector<HostFunction>& overloads) {
    writer.number(overloads.size());
    for (const auto& function : overloads) {
        addTo(writer, function.signature.result);
        writer.number(function.signature.parameters.size());
        for (const auto& parameter : function.signature.parameters) {
            addTo(writer, parameter.type);
            writer.byte(parameter.isByRef ? 1 : 0);
            writer.byte(parameter.defaultValue ? 1 : 0);
            if (parameter.defaultValue) {
                writer.value(*parameter.defaultValue);
            }
        }
    }
}

void addTo(ByteWriter& writer, const Value& constant) {
    writer.value(constant);
}

} // namespace

Call::Call(std::filesystem::path folder, Print print, const std::atomic<bool>* cancelled)
: m_folder(std::move(folder))
, m_print(std::move(print))
, m_cancelled(cancelled) {}

auto Call::resolve(const std::string_view path) const -> std::filesystem::path {
    if (path.contains('\0')) {
        throw std::invalid_argument("A path can't contain the character 0");
    }
    auto result = m_folder / toPath(path);
    if (!result.has_root_directory()) {
        // `D:a.txt` depends on the process. Take it from the root of the drive.
        result = result.root_name() / "/" / result.relative_path();
    }
    return result.lexically_normal();
}

void Call::print(const std::string_view text) {
    m_column = columnAfter(text, m_column);
    if (m_print) {
        m_print(text);
    }
}

auto Call::isCancelled() const -> bool {
    return m_cancelled != nullptr && m_cancelled->load(std::memory_order_relaxed);
}

auto Call::finish() -> Status {
    Status result;
    for (const auto& [type, state] : m_states) {
        if (auto status = state->finish(*this); status.isFailure && !result.isFailure) {
            result = std::move(status);
        }
    }
    return result;
}

void Environment::constant(const std::string& name, Value value) {
    if (!value.type().isSimple()) {
        misuse(name, "a constant has to be a simple value");
    }
    add(name, std::move(value));
}

void Environment::setErrAfter(const std::initializer_list<std::string_view> names) {
    for (const auto name : names) {
        std::vector<HostFunction>* functions = nullptr;
        if (const auto it = m_statements.find(name); it != m_statements.end()) {
            functions = &it->second;
        } else if (const auto entry = m_entries.find(toLower(name)); entry != m_entries.end()) {
            functions = std::get_if<std::vector<HostFunction>>(&entry->second);
        }
        if (functions == nullptr) {
            misuse(std::string { name }, "there is no such function or statement");
        }
        for (auto& function : *functions) {
            function.setsErr = true;
        }
    }
}

auto Environment::find(const std::string_view name) const -> const Entry* {
    const auto it = m_entries.find(toLower(name));
    return it == m_entries.end() ? nullptr : &it->second;
}

auto Environment::hasNamespace(const std::string_view name) const -> bool {
    const auto prefix = toLower(name) + ".";
    const auto it = m_entries.lower_bound(prefix);
    return it != m_entries.end() && it->first.starts_with(prefix);
}

auto Environment::findStatement(const std::string_view name) const -> const std::vector<HostFunction>* {
    const auto it = m_statements.find(name);
    return it == m_statements.end() ? nullptr : &it->second;
}

auto Environment::names() const -> std::vector<std::string> {
    std::vector<std::string> names;
    names.reserve(m_entries.size());
    for (const auto& [name, entry] : m_entries) {
        names.push_back(name);
    }
    return names;
}

auto Environment::fingerprint() const -> std::uint64_t {
    ByteWriter writer;
    for (const auto& [name, entry] : m_entries) {
        writer.text(name);
        writer.number(entry.index());
        std::visit([&](const auto& content) { addTo(writer, content); }, entry);
    }
    writer.number(m_statements.size());
    for (const auto& [name, overloads] : m_statements) {
        writer.text(name);
        addTo(writer, overloads);
    }
    return hashOf(writer.bytes());
}

void Environment::checkName(const std::string& name) const {
    const std::string_view view { name };
    for (auto dot = view.find('.'); dot != std::string_view::npos; dot = view.find('.', dot + 1)) {
        const auto space = view.substr(0, dot);
        if (!isValidName(space.substr(space.rfind('.') + 1))) {
            misuse(name, "not a valid name");
        }
        if (find(space) != nullptr) {
            misuse(name, quote(space) + " isn't a namespace");
        }
    }
    if (!isValidName(view.substr(view.rfind('.') + 1))) {
        misuse(name, "not a valid name");
    }
    if (hasNamespace(name)) {
        misuse(name, "there is a namespace with this name");
    }
    // After a dot, scripts can use reserved words.
    const auto first = view.substr(0, view.find('.'));
    if (const auto* word = findReservedWord(first); word != nullptr && (!isFunctionWord(word->kind) || first != view)) {
        misuse(name, "a word of the language");
    }
}

void Environment::add(const std::string& name, Entry entry) {
    checkName(name);
    if (!m_entries.try_emplace(toLower(name), std::move(entry)).second) {
        misuse(name, "the name is already used");
    }
}

void Environment::addFunction(HostFunction function, const std::span<const ParameterName> parameters) {
    checkName(function.name);
    setParameters(function, parameters);
    const auto [it, isNew] = m_entries.try_emplace(toLower(function.name), std::vector<HostFunction> {});
    auto* overloads = std::get_if<std::vector<HostFunction>>(&it->second);
    if (overloads == nullptr) {
        misuse(function.name, "the name is already used");
    }
    addOverload(*overloads, std::move(function));
}

void Environment::addStatement(HostFunction function, const std::span<const ParameterName> parameters) {
    if (std::ranges::find(kStatements, function.name) == kStatements.end()) {
        misuse(function.name, "there is no such statement");
    }
    setParameters(function, parameters);
    auto& overloads = m_statements[function.name];
    addOverload(overloads, std::move(function));
}

void Environment::setParameters(HostFunction& function, const std::span<const ParameterName> parameters) {
    auto& targets = function.signature.parameters;
    if (targets.size() != parameters.size()) {
        misuse(function.name, "needs a name for each parameter");
    }
    for (std::size_t index = 0; index < targets.size(); index++) {
        auto& target = targets[index];
        const auto& source = parameters[index];
        target.name = source.name;
        if (source.defaultValue) {
            const auto type = source.defaultValue->type();
            if (type != target.type && !(type.isNumber() && target.type.isNumber())) {
                misuse(function.name, "wrong type for the default value of " + quote(source.name));
            }
            auto value = convert(*source.defaultValue, target.type.base);
            if (!value) {
                misuse(function.name, describe(value.error()));
            }
            target.defaultValue = *std::move(value);
        } else if (index > 0 && targets[index - 1].defaultValue) {
            misuse(function.name, quote(source.name) + " needs a default value like the parameter before it");
        }
    }
}

void Environment::addOverload(std::vector<HostFunction>& overloads, HostFunction function) {
    if (std::ranges::any_of(overloads, [&](const auto& other) { return haveSameTypes(other.signature, function.signature); })) {
        misuse(function.name, "there is a function with the same parameters");
    }
    overloads.push_back(std::move(function));
}

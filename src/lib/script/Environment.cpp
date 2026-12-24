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
constexpr std::array<std::string_view, 12> kStatements { "Open", "Open Pipe", "Close", "Print #", "Write #", "Input #", "Line Input #", "Get", "Put", "Seek #", "Mid =", "Err =" };

auto haveSameTypes(const Signature& left, const Signature& right) -> bool {
    return std::ranges::equal(left.parameters, right.parameters, [](const Parameter& one, const Parameter& other) { return one.type == other.type && one.isAny == other.isAny; });
}

void addTo(ByteWriter& writer, const Type& type) {
    writer.byte(static_cast<std::uint8_t>(type.base));
    writer.number(type.containers);
    if (type.record != nullptr) {
        writer.text(type.record->name);
        writer.number(type.record->fields.size());
        for (const auto& field : type.record->fields) {
            writer.text(field.name);
            addTo(writer, field.type);
        }
    }
}

void addTo(ByteWriter& writer, const HostVariable& variable) {
    addTo(writer, variable.type);
    writer.byte(variable.set ? 1 : 0);
}

void addTo(ByteWriter& writer, const Signature& signature) {
    addTo(writer, signature.result);
    writer.number(signature.parameters.size());
    for (const auto& parameter : signature.parameters) {
        addTo(writer, parameter.type);
        writer.byte(parameter.isByRef ? 1 : 0);
        writer.byte(parameter.isAny ? 1 : 0);
        writer.byte(parameter.defaultValue ? 1 : 0);
        if (parameter.defaultValue) {
            writer.value(*parameter.defaultValue);
        }
    }
}

void addTo(ByteWriter& writer, const std::vector<HostFunction>& overloads) {
    writer.number(overloads.size());
    for (const auto& function : overloads) {
        addTo(writer, function.signature);
    }
}

void addTo(ByteWriter& writer, const Value& constant) {
    writer.value(constant);
}

} // namespace

Call::Call(std::filesystem::path folder, Print print, const std::atomic<bool>* cancelled, const std::size_t memoryLimit)
: m_folder(std::move(folder))
, m_print(std::move(print))
, m_cancelled(cancelled)
, m_memory(memoryLimit) {}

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

void Call::append(std::string& text, const std::string_view added) const {
    if (const auto size = text.size() + added.size(); size > text.capacity()) {
        const auto capacity = std::max(size, text.capacity() + (text.capacity() / 2));
        reserve(capacity);
        text.reserve(capacity);
    }
    text += added;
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

auto Environment::findType(const std::string_view name) const -> const Type* {
    const auto it = m_types.find(toLower(name));
    return it == m_types.end() ? nullptr : &it->second;
}

auto Environment::findProcedure(const std::string_view name) const -> const HostProcedure* {
    const auto it = m_procedures.find(toLower(name));
    return it == m_procedures.end() ? nullptr : &it->second;
}

auto Environment::hasNamespace(const std::string_view name) const -> bool {
    const auto prefix = toLower(name) + ".";
    const auto isIn = [&](const auto& names) {
        const auto it = names.lower_bound(prefix);
        return it != names.end() && it->first.starts_with(prefix);
    };
    return isIn(m_entries) || isIn(m_types);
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
    writer.number(m_procedures.size());
    for (const auto& [name, procedure] : m_procedures) {
        writer.text(name);
        addTo(writer, procedure.signature);
    }
    writer.number(m_types.size());
    for (const auto& [name, type] : m_types) {
        writer.text(name);
        addTo(writer, type);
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
    // After a dot, scripts can use reserved words.
    const auto first = view.substr(0, view.find('.'));
    if (const auto* word = findReservedWord(first); word != nullptr && (!isFunctionWord(word->kind) || first != view)) {
        misuse(name, "a word of the language");
    }
}

void Environment::add(const std::string& name, Entry entry) {
    checkName(name);
    if (hasNamespace(name)) {
        misuse(name, "there is a namespace with this name");
    }
    if (!m_entries.try_emplace(toLower(name), std::move(entry)).second) {
        misuse(name, "the name is already used");
    }
}

void Environment::addType(const std::string& name, const Type& type) {
    checkName(name);
    if (!m_types.try_emplace(toLower(name), type).second) {
        misuse(name, "the name is already used");
    }
}

void Environment::addTypesOf(const Type& type) {
    if (type.record == nullptr) {
        return;
    }
    const auto& record = *type.record;
    if (const auto* known = findType(record.name); known != nullptr && known->record == &record) {
        return;
    }
    addType(record.name, { .base = BaseType::Record, .containers = 0, .record = &record });
    std::set<std::string> names;
    for (const auto& field : record.fields) {
        if (!isValidName(field.name) || !names.insert(toLower(field.name)).second) {
            misuse(record.name, quote(field.name) + " can't be the name of a field");
        }
        addTypesOf(field.type);
    }
}

void Environment::addTypesOf(const Signature& signature) {
    addTypesOf(signature.result);
    for (const auto& parameter : signature.parameters) {
        addTypesOf(parameter.type);
    }
}

void Environment::addProcedure(HostProcedure procedure, const std::span<const ParameterName> parameters) {
    const auto name = procedure.name;
    checkName(name);
    setParameters(name, procedure.signature, parameters);
    if (std::ranges::any_of(parameters, [](const ParameterName& parameter) { return parameter.defaultValue.has_value(); })) {
        misuse(name, "default values have no use here");
    }
    addTypesOf(procedure.signature);
    if (find(name) != nullptr || !m_procedures.try_emplace(toLower(name), std::move(procedure)).second) {
        misuse(name, "the name is already used");
    }
}

void Environment::addFunction(HostFunction function, const std::span<const ParameterName> parameters) {
    checkName(function.name);
    if (hasNamespace(function.name)) {
        misuse(function.name, "there is a namespace with this name");
    }
    setParameters(function.name, function.signature, parameters);
    addTypesOf(function.signature);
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
    setParameters(function.name, function.signature, parameters);
    addTypesOf(function.signature);
    auto& overloads = m_statements[function.name];
    addOverload(overloads, std::move(function));
}

void Environment::setParameters(const std::string& name, Signature& signature, const std::span<const ParameterName> parameters) {
    constexpr std::string_view kAny = "Any ";
    auto& targets = signature.parameters;
    if (targets.size() != parameters.size()) {
        misuse(name, "needs a name for each parameter");
    }
    for (std::size_t index = 0; index < targets.size(); index++) {
        auto& target = targets[index];
        const auto& source = parameters[index];
        target.isAny = source.name.starts_with(kAny);
        target.name = source.name.substr(target.isAny ? kAny.size() : 0);
        if (source.defaultValue) {
            const auto type = source.defaultValue->type();
            if (type != target.type && !(type.isNumber() && target.type.isNumber())) {
                misuse(name, "wrong type for the default value of " + quote(source.name));
            }
            auto value = convert(*source.defaultValue, target.type.base);
            if (!value) {
                misuse(name, describe(value.error()));
            }
            target.defaultValue = *std::move(value);
        } else if (index > 0 && targets[index - 1].defaultValue) {
            misuse(name, quote(source.name) + " needs a default value like the parameter before it");
        }
    }
}

void Environment::addOverload(std::vector<HostFunction>& overloads, HostFunction function) {
    if (std::ranges::any_of(overloads, [&](const auto& other) { return haveSameTypes(other.signature, function.signature); })) {
        misuse(function.name, "there is a function with the same parameters");
    }
    overloads.push_back(std::move(function));
}

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Names.hpp"
#include "script/Token.hpp"
using namespace fbide::script;

namespace {

auto join(const std::string_view space, const std::string_view name) -> std::string {
    std::string path { space };
    if (!path.empty()) {
        path += '.';
    }
    return path += name;
}

/// The namespace around `space`, or an empty text outside of all.
auto parentOf(const std::string& space) -> std::string {
    const auto dot = space.rfind('.');
    return dot == std::string::npos ? std::string {} : space.substr(0, dot);
}

auto isFound(const Names::Meaning& meaning) -> bool {
    return !std::holds_alternative<std::monostate>(meaning);
}

} // namespace

Names::Names(const Environment& environment)
: m_environment(environment) {}

Names::OpenNamespace::OpenNamespace(Names& names, const std::string_view path)
: m_restore(names.m_namespace) {
    if (path.empty()) {
        return;
    }
    const auto outer = names.m_namespace.size();
    names.m_namespace = join(names.m_namespace, path);
    // `A.B` declares `A` too.
    for (auto space = names.m_namespace; space.size() > outer; space = parentOf(space)) {
        names.m_namespaces.insert(toLower(space));
    }
}

// ---------------------------------------------------------------------------
// Declarations
// ---------------------------------------------------------------------------

auto Names::declare(const std::string& name, Symbol symbol) -> bool {
    const auto isMember = !isInScope() && isEnum({ .path = m_namespace });
    if (!isMember && isNamespace(name)) {
        return false;
    }
    if (isInScope()) {
        return m_scopes.back().symbols.try_emplace(toLower(name), std::move(symbol)).second;
    }
    return m_symbols.try_emplace(toLower(fullName(name)), std::move(symbol)).second;
}

auto Names::declareType(const std::string& name, const Type& type) -> bool {
    return !isNamespace(name) && m_types.try_emplace(toLower(fullName(name)), type).second;
}

auto Names::declareEnum(const std::string& name, const bool isExplicit) -> bool {
    const auto path = fullName(name);
    const auto key = toLower(path);
    if (m_symbols.contains(key) || !declareType(name, { .base = BaseType::Integer })) {
        return false;
    }
    m_namespaces.insert(key);
    m_enums.insert(key);
    if (!isExplicit) {
        m_openEnums[toLower(m_namespace)].push_back(path);
    }
    return true;
}

auto Names::isEnum(const Namespace& space) const -> bool {
    return m_enums.contains(toLower(space.path));
}

void Names::use(const Namespace& used) {
    (isInScope() ? m_scopes.back().used : m_used[toLower(m_namespace)]).push_back(used.path);
}

auto Names::fullName(const std::string& name) const -> std::string {
    return join(m_namespace, name);
}

auto Names::isHidden(const std::string_view path) const -> bool {
    return isInProcedure() && m_symbols.contains(toLower(path.starts_with('.') ? path.substr(1) : path));
}

auto Names::isNamespace(const std::string& name) const -> bool {
    if (m_namespaces.empty()) {
        return false;
    }
    const auto meaning = find(name);
    const auto* space = std::get_if<Namespace>(&meaning);
    if (space == nullptr || !m_namespaces.contains(toLower(space->path))) {
        return false;
    }
    return !isEnum(*space) || (!isInScope() && toLower(space->path) == toLower(fullName(name)));
}

// ---------------------------------------------------------------------------
// Search
// ---------------------------------------------------------------------------

auto Names::find(const std::string_view path, const Kind kind) const -> Meaning {
    const auto dot = path.rfind('.');
    if (dot == std::string_view::npos) {
        return findVisible(std::string { path }, kind);
    }
    const std::string name { path.substr(dot + 1) };
    if (dot == 0) {
        return findIn({}, name, kind);
    }
    auto base = find(path.substr(0, dot), Kind::Name);
    if (const auto* space = std::get_if<Namespace>(&base)) {
        return findIn(space->path, name, kind);
    }
    return std::holds_alternative<Ambiguity>(base) ? std::move(base) : Meaning {};
}

auto Names::findIn(const std::string& space, const std::string& name, const Kind kind) const -> Meaning {
    const auto path = join(space, name);
    if (auto meaning = findInScript(path, kind); isFound(meaning)) {
        return meaning;
    }
    if (auto meaning = findInHost(path, kind); isFound(meaning)) {
        return meaning;
    }
    std::vector<std::string> used;
    addUsed(space, used);
    return findUsed(std::move(used), name, kind);
}

auto Names::findVisible(const std::string& name, const Kind kind) const -> Meaning {
    if (kind == Kind::Name) {
        const auto key = toLower(name);
        for (const auto& scope : m_scopes | std::views::reverse) {
            if (const auto it = scope.symbols.find(key); it != scope.symbols.end()) {
                return &it->second;
            }
        }
    }

    // The namespaces around, innermost first, and what is outside of them.
    std::vector<std::string> spaces { m_namespace };
    while (!spaces.back().empty()) {
        spaces.push_back(parentOf(spaces.back()));
    }
    for (const auto& space : spaces) {
        if (auto meaning = findInScript(join(space, name), kind); isFound(meaning)) {
            return meaning;
        }
    }
    for (const auto& space : spaces) {
        if (auto meaning = findInHost(join(space, name), kind); isFound(meaning)) {
            return meaning;
        }
    }

    std::vector<std::string> used;
    for (const auto& scope : m_scopes) {
        std::ranges::copy(scope.used, std::back_inserter(used));
    }
    for (const auto& space : spaces) {
        addUsed(space, used);
    }
    return findUsed(std::move(used), name, kind);
}

auto Names::findUsed(std::vector<std::string> spaces, const std::string& name, const Kind kind) const -> Meaning {
    if (spaces.empty()) {
        return {};
    }
    // Add those that they use. Each counts once, as two can use each other.
    std::unordered_set<std::string> known;
    std::vector<std::string> all;
    for (std::size_t index = 0; index < spaces.size(); index++) {
        auto space = std::move(spaces[index]);
        if (known.insert(toLower(space)).second) {
            addUsed(space, spaces);
            all.push_back(std::move(space));
        }
    }

    const auto search = [&](const auto& findInOne) -> Meaning {
        Meaning result;
        std::string first;
        for (const auto& space : all) {
            const auto path = join(space, name);
            auto meaning = findInOne(path);
            if (!isFound(meaning)) {
                continue;
            }
            if (isFound(result)) {
                return Ambiguity { .first = first, .second = path };
            }
            result = std::move(meaning);
            first = path;
        }
        return result;
    };
    if (auto meaning = search([&](const std::string& path) { return findInScript(path, kind); }); isFound(meaning)) {
        return meaning;
    }
    return search([&](const std::string& path) { return findInHost(path, kind); });
}

auto Names::findInScript(const std::string& fullName, const Kind kind) const -> Meaning {
    const auto key = toLower(fullName);
    if (kind == Kind::Type) {
        const auto it = m_types.find(key);
        return it == m_types.end() ? Meaning {} : Meaning { it->second };
    }
    if (const auto it = m_symbols.find(key); it != m_symbols.end()) {
        const auto* variable = std::get_if<Variable>(&it->second);
        if (variable == nullptr || variable->isShared || !isInProcedure()) {
            return &it->second;
        }
    }
    return m_namespaces.contains(key) ? Meaning { Namespace { .path = fullName } } : Meaning {};
}

auto Names::findInHost(const std::string& fullName, const Kind kind) const -> Meaning {
    if (kind == Kind::Type) {
        const auto* type = m_environment.findType(fullName);
        return type == nullptr ? Meaning {} : Meaning { *type };
    }
    if (const auto* entry = m_environment.find(fullName)) {
        return entry;
    }
    return m_environment.hasNamespace(fullName) ? Meaning { Namespace { .path = fullName } } : Meaning {};
}

void Names::addUsed(const std::string& space, std::vector<std::string>& list) const {
    const auto key = toLower(space);
    for (const auto* spaces : { &m_openEnums, &m_used }) {
        if (const auto it = spaces->find(key); it != spaces->end()) {
            std::ranges::copy(it->second, std::back_inserter(list));
        }
    }
}

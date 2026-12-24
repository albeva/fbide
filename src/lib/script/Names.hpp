//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "script/Environment.hpp"

namespace fbide::script {
struct Procedure;

/**
 * The names that a script declares and that the host provides, and the rules
 * for finding them.
 *
 * A path is a name as a script writes it: `name`, `Space.name`, or `.name` for
 * one outside of all namespaces. As in FreeBASIC, a name without a namespace is
 * searched in the blocks of the procedure, in the namespaces around it, outside
 * of them, and last in those of `Using`. Names of the script come before names
 * of the host.
 */
class Names final {
public:
    NO_COPY_AND_MOVE(Names)

    /// Variable of the script. The slot belongs to its procedure.
    struct Variable {
        Type type;
        std::size_t slot = 0;
        bool isShared = false;
    };
    using Symbol = std::variant<Variable, Value, const Procedure*>;

    struct Namespace {
        std::string path;
    };
    /// Two of the names that `Using` offers.
    struct Ambiguity {
        std::string first;
        std::string second;
    };
    /// What a path stands for. The first one means nothing.
    using Meaning = std::variant<std::monostate, const Symbol*, Type, const Environment::Entry*, Namespace, Ambiguity>;

    /// The body of a procedure, or a block, while it exists.
    class OpenScope;
    /// `Namespace path ... End Namespace` while it exists.
    class OpenNamespace;

    explicit Names(const Environment& environment);

    /// Add a name to the innermost scope or namespace. False when it is taken.
    auto declare(const std::string& name, Symbol symbol) -> bool;
    auto declareType(const std::string& name, const Type& type) -> bool;
    /// Add an `Enum`: a namespace for its members, and a name for `Integer`.
    /// Without `isExplicit`, its members are found as if after `Using`.
    auto declareEnum(const std::string& name, bool isExplicit) -> bool;
    /// Search in a namespace too, until the innermost scope or namespace ends.
    void use(const Namespace& used);
    [[nodiscard]] auto isEnum(const Namespace& space) const -> bool;
    /// Forget `use` outside of procedures and blocks, to read the script again.
    void forgetUsed() { m_used.clear(); }

    [[nodiscard]] auto find(std::string_view path) const -> Meaning { return find(path, Kind::Name); }
    /// Find `name` in a namespace.
    [[nodiscard]] auto findIn(const Namespace& space, const std::string& name) const -> Meaning { return findIn(space.path, name, Kind::Name); }
    /// Find a type of the script or the host.
    [[nodiscard]] auto findType(std::string_view path) const -> Meaning { return find(path, Kind::Type); }

    /// `name` with the current namespace in front.
    [[nodiscard]] auto fullName(const std::string& name) const -> std::string;
    [[nodiscard]] auto isInNamespace() const -> bool { return !m_namespace.empty(); }
    [[nodiscard]] auto isInScope() const -> bool { return !m_scopes.empty(); }
    /// Whether this is a variable of the main program that the current procedure
    /// can't use.
    [[nodiscard]] auto isHidden(std::string_view path) const -> bool;

private:
    enum class Kind : std::uint8_t {
        Name,
        Type,
    };
    struct Scope {
        std::unordered_map<std::string, Symbol> symbols;
        std::vector<std::string> used;
        bool isProcedure = false;
    };

    [[nodiscard]] auto find(std::string_view path, Kind kind) const -> Meaning;
    [[nodiscard]] auto findIn(const std::string& space, const std::string& name, Kind kind) const -> Meaning;
    /// Find a name that has no namespace.
    [[nodiscard]] auto findVisible(const std::string& name, Kind kind) const -> Meaning;
    /// Find a name through `Using`. Namespaces also offer what they use themselves.
    [[nodiscard]] auto findUsed(std::vector<std::string> spaces, const std::string& name, Kind kind) const -> Meaning;
    [[nodiscard]] auto findInScript(const std::string& fullName, Kind kind) const -> Meaning;
    [[nodiscard]] auto findInHost(const std::string& fullName, Kind kind) const -> Meaning;
    /// Whether the script has a namespace that a new `name` would hide. An
    /// `Enum` counts only in the same place, so that `mode As Mode` is possible.
    [[nodiscard]] auto isNamespace(const std::string& name) const -> bool;
    [[nodiscard]] auto isInProcedure() const -> bool { return isInScope() && m_scopes.front().isProcedure; }
    /// Add the namespaces that `space` uses, with those of its enumerations.
    void addUsed(const std::string& space, std::vector<std::string>& list) const;

    const Environment& m_environment;
    // Declarations outside of procedures and blocks. The keys are full names in lower case.
    std::unordered_map<std::string, Symbol> m_symbols;
    std::unordered_map<std::string, Type> m_types;
    std::unordered_set<std::string> m_namespaces;
    std::unordered_set<std::string> m_enums;                               ///< Those of `m_namespaces` that are an `Enum`.
    std::unordered_map<std::string, std::vector<std::string>> m_openEnums; ///< Without `Explicit`, by the namespace around them.
    std::unordered_map<std::string, std::vector<std::string>> m_used;

    std::string m_namespace;     ///< Being read. Empty outside of all.
    std::vector<Scope> m_scopes; ///< Of the current procedure or block, the innermost last.
};

class Names::OpenScope final {
public:
    NO_COPY_AND_MOVE(OpenScope)
    explicit OpenScope(Names& names, const bool isProcedure = false)
    : m_names(names) {
        names.m_scopes.push_back({ .symbols = {}, .used = {}, .isProcedure = isProcedure });
    }
    ~OpenScope() { m_names.m_scopes.pop_back(); }

private:
    Names& m_names;
};

class Names::OpenNamespace final {
public:
    NO_COPY_AND_MOVE(OpenNamespace)
    /// `path` is empty when the parser couldn't read it.
    OpenNamespace(Names& names, std::string_view path);

private:
    ValueRestorer<std::string> m_restore;
};

} // namespace fbide::script

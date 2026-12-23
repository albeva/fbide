//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "script/HostTypes.hpp"

namespace fbide::script {

/**
 * What a script can use besides the language: constants, variables and
 * functions of the host. Scripts can use nothing that isn't in here.
 *
 *     env.constant("App.Version", "0.6.0");
 *     env.variable("Build.Profile", [&] { return profile; });
 *     env.function("Greeting", { "who" }, [](const std::string& who) { return "Hi " + who; });
 *
 * Types come from the C++ code: `bool`, `std::int64_t`, `double`, `std::string`,
 * and for parameters and variables `std::vector` of these. Dots put a name in a
 * namespace, as in `App.Version` or `App.Editor.Open`.
 * Wrong use, such as a name that is taken, throws `std::invalid_argument`,
 * because it is a mistake in the host and not in a script.
 *
 * Fill it, then use it as `std::shared_ptr<const Environment>`.
 */
class Environment final {
public:
    /// What a name stands for. Several functions can share a name.
    using Entry = std::variant<Value, HostVariable, std::vector<HostFunction>>;

    /// A value that is known when a script is checked.
    void constant(const std::string& name, Value value);

    /// A variable that is read from the host each time a script uses it.
    template<typename Getter>
    void variable(const std::string& name, Getter getter) {
        addVariable<Getter>(name, std::move(getter), {});
    }

    /// The same for a variable that scripts can change.
    template<typename Getter, typename Setter>
    void variable(const std::string& name, Getter getter, Setter setter) {
        using T = std::remove_cvref_t<std::invoke_result_t<Getter>>;
        addVariable<Getter>(name, std::move(getter), [setter = std::move(setter)](const Value& value) { setter(detail::fromValue<T>(value)); });
    }

    /**
     * A function or lambda. Its parameters and result give the signature:
     * `T&` is `ByRef`, and `void` makes a `Sub`. It can take a `Call&` first,
     * return a `Status`, or return `std::expected<T, std::string>` to stop the
     * script with a message, or `Raised` in place of the text. C++ doesn't know the names of the parameters, so
     * they are needed here: `{ "symbol", { "value", "default" } }`.
     */
    template<typename F>
    void function(const std::string& name, const std::initializer_list<ParameterName> parameters, F callable) {
        addFunction(bind(name, std::move(callable)), parameters);
    }

    /**
     * What a statement with a syntax of its own does. The parser knows these:
     * `Open`, `Open Pipe`, `Close`, `Print #`, `Write #`, `Input #`,
     * `Line Input #`, `Get`, `Put`, `Seek #` and `Err =`. Otherwise like `function`.
     */
    template<typename F>
    void statement(const std::string& name, const std::initializer_list<ParameterName> parameters, F callable) {
        addStatement(bind(name, std::move(callable)), parameters);
    }

    /// Let `Err` have the result of these functions and statements each time,
    /// so 0 after a success. An error that goes to a handler always sets it.
    void setErrAfter(std::initializer_list<std::string_view> names);

    /// Find a full name such as `App.Editor.Open`, ignoring case.
    [[nodiscard]] auto find(std::string_view name) const -> const Entry*;
    /// Whether there are names in a namespace such as `App` or `App.Editor`.
    [[nodiscard]] auto hasNamespace(std::string_view name) const -> bool;
    /// The forms of a statement, or nullptr when the host doesn't provide it.
    [[nodiscard]] auto findStatement(std::string_view name) const -> const std::vector<HostFunction>*;
    /// All names in lower case, sorted.
    [[nodiscard]] auto names() const -> std::vector<std::string>;
    /// A number that is the same for environments in which every script means
    /// the same. Values of variables don't count, as scripts read them later.
    [[nodiscard]] auto fingerprint() const -> std::uint64_t;

private:
    template<typename F>
    [[nodiscard]] static auto bind(const std::string& name, F callable) -> HostFunction {
        using Binder = detail::BinderFor<F>;
        return { .name = name, .signature = Binder::signature(), .invoke = Binder::invoker(std::move(callable)) };
    }

    template<typename Getter>
    void addVariable(const std::string& name, Getter getter, std::function<void(const Value&)> setter) {
        using T = std::remove_cvref_t<std::invoke_result_t<Getter>>;
        add(name, HostVariable { .name = name, .type = detail::typeOf<T>(), .get = [getter = std::move(getter)] { return detail::toValue<T>(getter()); }, .set = std::move(setter) });
    }

    /// Refuse what scripts can't use as a name.
    void checkName(const std::string& name) const;
    void add(const std::string& name, Entry entry);
    void addFunction(HostFunction function, std::span<const ParameterName> parameters);
    void addStatement(HostFunction function, std::span<const ParameterName> parameters);
    /// Add what C++ doesn't know about the parameters.
    static void setParameters(HostFunction& function, std::span<const ParameterName> parameters);
    static void addOverload(std::vector<HostFunction>& overloads, HostFunction function);

    std::map<std::string, Entry, std::less<>> m_entries;
    std::map<std::string, std::vector<HostFunction>, std::less<>> m_statements;
};

} // namespace fbide::script

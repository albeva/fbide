//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include <chrono>
#include <expected>
#include "script/Diagnostic.hpp"
#include "script/Environment.hpp"

namespace fbide::script {

struct Bytecode;

/// Much more than the scripts of a project need, but not all of what the computer has.
inline constexpr std::size_t kDefaultMemoryLimit = std::size_t { 512 } * 1024 * 1024;

struct RunOptions {
    /// Current folder of the script at the start. Empty: that of the process.
    std::filesystem::path folder = {};
    /// Gets the output while the script runs, on the thread that runs it.
    std::function<void(std::string_view)> print = {};
    /// Set it to true from any thread to stop the script.
    const std::atomic<bool>* cancelled = nullptr;
    /// Longest time for the main program, and for each call from the host. A
    /// function of the host has to look at `Call::isCancelled` to end in time.
    std::chrono::milliseconds timeLimit {}; ///< Zero: no limit.
    /// Most bytes for the values of the script. It can use about an eighth more
    /// for a short time.
    std::size_t memoryLimit = kDefaultMemoryLimit; ///< Zero: no limit.
};

struct RunResult {
    int exitCode = 0;
    bool isCancelled = false;
    std::optional<Diagnostic> error = {};
};

/**
 * A script with its variables and open files, between its start and its end.
 *
 *     auto instance = script->start(options);
 *     if (const auto result = instance.run(); result.error) { ... }
 *     if (onSave.isIn(instance)) {
 *         const auto result = onSave(instance, path);
 *     }
 *
 * `run` executes the main program. After that the host can call procedures of
 * the script, which find the variables as the call before has left them. An
 * error in a call only ends this call. The script is over after `finish`, after
 * `End` anywhere in it, and after an error in the main program.
 *
 * Many scripts can run at the same time, each on its own thread. They share
 * only the `Environment`, so functions of the host have to allow that. A
 * single instance can move to another thread, but only one can use it at a
 * time. Wrong use throws `std::invalid_argument`. That includes calling a
 * script from a function that this script has called.
 */
class Instance final {
public:
    Instance(const Instance&) = delete;
    Instance(Instance&&) noexcept;
    auto operator=(const Instance&) -> Instance& = delete;
    auto operator=(Instance&&) noexcept -> Instance&;
    /// Closes files without telling about errors, unless `finish` was called.
    ~Instance();

    /// Execute the main program. Doesn't throw for errors in the script or in
    /// functions of the host.
    [[nodiscard]] auto run() -> RunResult;
    /// Whether the main program has ended, and the script isn't over.
    [[nodiscard]] auto isLoaded() const -> bool;
    /// End the script. Gives an error when a file couldn't be written.
    auto finish() -> RunResult;

    /// Whether the script has a procedure that `Environment::procedure` named.
    [[nodiscard]] auto has(std::string_view name) const -> bool;
    /**
     * Call such a procedure. The arguments need exactly the types of its
     * parameters. Those by reference can be different afterwards. Without a
     * value, the call has stopped: because of an error, because the host
     * cancelled it, or because the script used `End`.
     *
     * `ScriptProcedure` does the same with types of C++.
     */
    [[nodiscard]] auto call(std::string_view name, std::span<Value> arguments) -> std::expected<Value, RunResult>;

private:
    friend class Script;
    struct State;
    explicit Instance(std::unique_ptr<State> state);
    std::unique_ptr<State> m_state;
};

template<typename F>
class ScriptProcedure;

/**
 * A procedure of scripts as a function of C++, see `Environment::procedure`.
 * It knows only the name and types, so one is enough for all scripts.
 */
template<typename R, typename... Parameters>
class ScriptProcedure<R(Parameters...)> final {
    static_assert(std::is_void_v<R> || detail::SingleType<R>, "Not a type for a result");
    static_assert((detail::HostType<std::remove_cvref_t<Parameters>> && ...), "Not a type for a parameter");

public:
    explicit ScriptProcedure(std::string name)
    : m_name(std::move(name)) {}

    [[nodiscard]] static auto signature() -> Signature { return { .parameters = detail::parametersOf<Parameters...>(), .result = detail::Result<R>::type() }; }

    [[nodiscard]] auto isIn(const Instance& instance) const -> bool { return instance.has(m_name); }

    /// Call it, see `Instance::call`.
    auto operator()(Instance& instance, Parameters... parameters) const -> std::expected<R, RunResult> {
        std::array<Value, sizeof...(Parameters)> values { detail::toValue<std::remove_cvref_t<Parameters>>(parameters)... };
        auto result = instance.call(m_name, values);
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        [[maybe_unused]] auto value = values.begin();
        const auto writeBack = [&]<typename T>(T& parameter) { parameter = detail::fromValue<T>(*value); };
        ([&] {
            if constexpr (detail::isByRef<Parameters>) {
                writeBack(parameters);
            }
            ++value;
        }(),
            ...);
        if constexpr (std::is_void_v<R>) {
            return {};
        } else {
            return detail::fromValue<R>(*result);
        }
    }

private:
    std::string m_name;
};

} // namespace fbide::script

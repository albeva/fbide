//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Instance.hpp"
#include <stdexcept>
#include "script/InstanceState.hpp"
#include "script/Token.hpp"
using namespace fbide::script;

namespace {

/// Lets nothing else happen with a script while it runs.
class Running final {
public:
    NO_COPY_AND_MOVE(Running)
    explicit Running(std::atomic<bool>& isRunning)
    : m_isRunning(isRunning) {
        if (isRunning.exchange(true)) {
            throw std::invalid_argument("The script is already running");
        }
    }
    ~Running() { m_isRunning = false; }

private:
    std::atomic<bool>& m_isRunning;
};

} // namespace

Instance::Instance(std::unique_ptr<State> state)
: m_state(std::move(state)) {}

Instance::Instance(Instance&&) noexcept = default;
auto Instance::operator=(Instance&&) noexcept -> Instance& = default;
Instance::~Instance() = default;

auto Instance::State::complete(RunResult result) const -> RunResult {
    if (result.error) {
        result.error->origin = origin;
        result.error->message = toValidUtf8(std::move(result.error->message));
    }
    return result;
}

auto Instance::State::finishAfter(RunResult result) -> RunResult {
    if (machine.isOver() && !result.error && !result.isCancelled) {
        if (auto end = machine.finish(); end.error || end.isCancelled) {
            result = std::move(end);
        }
    }
    return complete(std::move(result));
}

auto Instance::run() -> RunResult {
    auto& state = *m_state;
    const Running running { state.isRunning };
    if (std::exchange(state.isStarted, true)) {
        throw std::invalid_argument("The script has already run");
    }
    return state.finishAfter(state.machine.run());
}

auto Instance::isLoaded() const -> bool {
    return m_state->isStarted && !m_state->machine.isOver();
}

auto Instance::finish() -> RunResult {
    auto& state = *m_state;
    const Running running { state.isRunning };
    state.isStarted = true;
    return state.machine.isOver() ? RunResult {} : state.complete(state.machine.finish());
}

auto Instance::has(const std::string_view name) const -> bool {
    return m_state->find(name) != nullptr;
}

auto Instance::call(const std::string_view name, const std::span<Value> arguments) -> std::expected<Value, RunResult> {
    auto& state = *m_state;
    const Running running { state.isRunning };
    const auto* entryPoint = state.find(name);
    if (entryPoint == nullptr || !isLoaded()) {
        throw std::invalid_argument(quote(name) + (entryPoint == nullptr ? " isn't in the script" : " needs a script that has run and isn't over"));
    }
    const auto& signature = state.environment->findProcedure(name)->signature;
    if (!std::ranges::equal(signature.parameters, arguments, {}, &Parameter::type, &Value::type)) {
        throw std::invalid_argument("Wrong arguments for " + quote(name));
    }
    Value value;
    if (auto result = state.machine.call(*entryPoint, arguments, value); result.error || result.isCancelled || state.machine.isOver()) {
        return std::unexpected(state.finishAfter(std::move(result)));
    }
    return value;
}

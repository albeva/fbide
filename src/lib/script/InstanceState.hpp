//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "script/Machine.hpp"
#include "script/Token.hpp"

namespace fbide::script {

/// What an `Instance` has. It can outlive its `Script`.
struct Instance::State {
    NO_COPY_AND_MOVE(State)
    State(std::shared_ptr<const Environment> hostEnvironment, std::shared_ptr<const Bytecode> code, std::string name, const RunOptions& options)
    : environment(std::move(hostEnvironment))
    , bytecode(std::move(code))
    , origin(std::move(name))
    , machine(*bytecode, options) {}
    ~State() = default;

    /// Find a procedure for the host, ignoring case.
    [[nodiscard]] auto find(const std::string_view name) const -> const EntryPoint* {
        const auto it = std::ranges::find(bytecode->entryPoints, toLower(name), &EntryPoint::name);
        return it == bytecode->entryPoints.end() ? nullptr : &*it;
    }
    /// Add what the machine doesn't know about an error.
    [[nodiscard]] auto complete(RunResult result) const -> RunResult;
    /// The same after code was executed. When that has used `End`, files still
    /// have to be closed.
    [[nodiscard]] auto finishAfter(RunResult result) -> RunResult;

    std::shared_ptr<const Environment> environment;
    std::shared_ptr<const Bytecode> bytecode;
    std::string origin;
    Machine machine;
    bool isStarted = false;
    std::atomic<bool> isRunning = false;
};

} // namespace fbide::script

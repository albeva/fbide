//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include <ctime>
#include "script/HostTypes.hpp"

namespace fbide::script {

/// Environment variable of this process as UTF-8, or empty text.
[[nodiscard]] auto environmentVariable(const std::string& name) -> std::string;

/**
 * Environment variables as a run sees them: those of the process, and what the
 * script changed. The process keeps its own.
 */
class EnvironmentVariables final : public RunState {
public:
    /// Orders names. They ignore the case of letters on Windows.
    struct NameOrder {
        [[nodiscard]] auto operator()(const std::string& left, const std::string& right) const -> bool;
    };
    /// New values. An empty one removes the variable.
    using Changes = std::map<std::string, std::string, NameOrder>;

    [[nodiscard]] auto get(const std::string& name) const -> std::string;
    void set(const std::string& name, std::string value) { m_changes.insert_or_assign(name, std::move(value)); }
    [[nodiscard]] auto changes() const -> const Changes& { return m_changes; }

private:
    Changes m_changes;
};

/// Reason in English for the usual errors of files.
[[nodiscard]] auto describe(const std::error_code& error) -> std::string;
/// Reason for the last failure of a stream. Set `errno` to 0 before using it.
[[nodiscard]] auto streamError() -> std::string;

/// Status for a failure: what was tried, and why it didn't work.
[[nodiscard]] auto failure(const std::string& action, const std::string& reason, std::int64_t code = 1) -> Status;

[[nodiscard]] auto localTime(std::time_t time) -> std::tm;

[[nodiscard]] auto isFolder(const std::filesystem::path& path) -> bool;
/// Whether there is anything with this name, also a link to nothing.
[[nodiscard]] auto pathExists(const std::filesystem::path& path) -> bool;
/// When a file or folder was changed. Nullopt when there is none.
[[nodiscard]] auto lastChange(const std::filesystem::path& path) -> std::optional<std::time_t>;

} // namespace fbide::script

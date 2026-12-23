//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include <expected>
#include "script/Diagnostic.hpp"
#include "script/Environment.hpp"

namespace fbide::script {

struct Bytecode;

/// The text of a script, and where it is from.
struct Source {
    std::string_view text;
    /// What the host calls the script, as UTF-8: the path of its file, or for
    /// example "Game: before compile". Every error has it.
    std::string origin;
};

struct RunOptions {
    /// Current folder of the script at the start. Empty: that of the process.
    std::filesystem::path folder = {};
    /// Gets the output while the script runs, on the thread that runs it.
    std::function<void(std::string_view)> print = {};
    /// Set it to true from any thread to stop the script.
    const std::atomic<bool>* cancelled = nullptr;
};

struct RunResult {
    int exitCode = 0;
    bool isCancelled = false;
    std::optional<Diagnostic> error = {};
};

/// Why saved bytes can't be used. Compile the script again in all these cases.
enum class LoadError : std::uint8_t {
    Damaged,          ///< No saved script, or changed since then.
    OtherVersion,     ///< Saved by another version of FBIde.
    OtherSource,      ///< The script is different now.
    OtherEnvironment, ///< The host provides something different now.
};

/**
 * A script that has been checked and translated to bytecode. It can run any number of times and on any
 * thread. It starts no threads itself: `run` returns when the script has ended.
 */
class Script final {
public:
    /// Check a script completely. Gives all errors in the order of the source.
    [[nodiscard]] static auto compile(const Source& source, std::shared_ptr<const Environment> environment) -> std::expected<Script, std::vector<Diagnostic>>;

    /**
     * Make a script from what `save` gave, without reading `source` again.
     * This works only when `compile` would give the same. The origin can be another one.
     *
     * The bytes have to come from a place that only the user can write to. A
     * file that was made to do harm isn't noticed, and can crash the process.
     */
    [[nodiscard]] static auto load(std::string_view bytes, const Source& source, std::shared_ptr<const Environment> environment) -> std::expected<Script, LoadError>;

    /// The script as bytes for `load`, for example to keep them in a cache.
    [[nodiscard]] auto save() const -> std::string;

    Script(const Script&) = delete;
    Script(Script&&) noexcept;
    auto operator=(const Script&) -> Script& = delete;
    auto operator=(Script&&) noexcept -> Script&;
    ~Script();

    /// Run from the start with fresh variables. Doesn't throw for errors in the
    /// script or in functions of the host.
    [[nodiscard]] auto run(const RunOptions& options) const -> RunResult;

private:
    Script(std::shared_ptr<const Environment> environment, std::unique_ptr<const Bytecode> bytecode, std::uint64_t sourceHash, std::string origin);

    std::shared_ptr<const Environment> m_environment;
    std::unique_ptr<const Bytecode> m_bytecode;
    std::uint64_t m_sourceHash;
    std::string m_origin;
};

} // namespace fbide::script

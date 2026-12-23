//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "script/HostTypes.hpp"
#include "script/library/ScriptFile.hpp"

namespace fbide::script {

/// The open files of a run by their numbers.
class Files final : public RunState {
public:
    static constexpr std::int64_t kMaxNumber = 255;

    struct Entry {
        std::string name; ///< For messages.
        ScriptFile file;
        bool isBinary = false;
        /// Gets everything that was written, when the file is closed. For pipes.
        std::function<Status(const std::string&)> receiver = {};
    };

    /// Why a file can't be opened with this number. Nullopt when it can.
    [[nodiscard]] auto whyNotFree(std::int64_t number) const -> std::optional<std::string>;
    /// Reason of a failure when no file has this number.
    [[nodiscard]] static auto notOpen(std::int64_t number) -> std::string { return "no file has the number " + std::to_string(number); }
    /// Lowest number that isn't used, or 0.
    [[nodiscard]] auto freeNumber() const -> std::int64_t;
    void add(std::int64_t number, Entry entry);
    [[nodiscard]] auto find(std::int64_t number) -> Entry*;

    [[nodiscard]] auto close(std::int64_t number) -> Status;
    /// Close all in the order of their numbers. Gives the first failure.
    [[nodiscard]] auto closeAll() -> Status;
    [[nodiscard]] auto finish(Call& /* call */) -> Status override { return closeAll(); }

private:
    std::map<std::int64_t, Entry> m_entries;
};

} // namespace fbide::script

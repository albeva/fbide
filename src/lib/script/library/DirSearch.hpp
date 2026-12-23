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

/// Attributes of files as in `dir.bi`.
enum class FileAttribute : std::uint8_t {
    ReadOnly = 0x01,
    Hidden = 0x02,
    System = 0x04,
    Directory = 0x10,
    Archive = 0x20,
};

/// The search of `Dir`, which goes on with each call.
class DirSearch final : public RunState {
public:
    struct Entry {
        std::string name {};
        std::int64_t attributes = 0;
    };

    /// Look for names in a folder. The last part of `pattern`, an absolute
    /// path, can have wildcards. Finds what has no attribute besides `allowed`.
    void start(const std::filesystem::path& pattern, std::int64_t allowed);
    /// The next one in sorted order. Has no name at the end.
    [[nodiscard]] auto next() -> Entry;

private:
    std::vector<Entry> m_entries;
    std::size_t m_position = 0;
};

} // namespace fbide::script

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include <expected>

namespace fbide::script {
class Call;

/**
 * An open file of a script, or a text that takes the place of one. Works with
 * bytes, and knows its position and size itself, as streams answer slowly.
 * Positions count from 0 here and from 1 in scripts.
 */
class ScriptFile final {
public:
    enum class Access : std::uint8_t {
        Read,
        Write,
        ReadWrite,
    };

    /// Open a file. `Write` replaces it when `isNew` is set. Otherwise it keeps
    /// what is there, and is created when it is missing.
    [[nodiscard]] static auto open(const std::filesystem::path& path, Access access, bool isNew) -> std::expected<ScriptFile, std::string>;
    /// A text in memory.
    [[nodiscard]] static auto fromText(std::string text, Access access) -> ScriptFile;

    [[nodiscard]] auto canRead() const -> bool { return m_access != Access::Write; }
    [[nodiscard]] auto canWrite() const -> bool { return m_access != Access::Read; }
    [[nodiscard]] auto position() const -> std::int64_t { return m_position; }
    [[nodiscard]] auto size() const -> std::int64_t { return m_size; }
    [[nodiscard]] auto isAtEnd() const -> bool { return m_position >= m_size; }
    /// Number of bytes since the last line end that was written.
    [[nodiscard]] auto column() const -> std::size_t { return m_column; }
    void seek(std::int64_t position);

    /// Up to `count` bytes. Less at the end.
    [[nodiscard]] auto read(std::int64_t count) -> std::string;
    /// The rest of the line, without its end. Accepts LF and CRLF.
    [[nodiscard]] auto readLine(const Call& call) -> std::string;
    /// The next value for `Input #`: up to a comma or the end of the line. A
    /// text can be in quotes. A number ends at a space as well.
    [[nodiscard]] auto readField(const Call& call, bool isText) -> std::string;

    /// False when it can't be written.
    [[nodiscard]] auto write(std::string_view text) -> bool;
    /// Write what is still in memory.
    [[nodiscard]] auto flush() -> bool;

private:
    ScriptFile(std::unique_ptr<std::iostream> stream, Access access, std::int64_t size);

    /// Get the stream to the position. Needed after `seek`, and between reading
    /// and writing.
    void prepare(bool isWriting);
    [[nodiscard]] auto next() -> std::optional<char>;
    /// Skip the character after the current one if it is `ch`.
    void skip(char ch);

    std::unique_ptr<std::iostream> m_stream;
    Access m_access;
    std::int64_t m_position = 0;
    std::int64_t m_size;
    std::size_t m_column = 0;
    bool m_isWriting = false; ///< Kind of the last operation.
    bool m_isMoved = true;    ///< Whether the stream isn't at the position.
};

} // namespace fbide::script

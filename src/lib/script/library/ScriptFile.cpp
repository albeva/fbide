//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/library/ScriptFile.hpp"
#include <cerrno>
#include <sstream>
#include "script/Columns.hpp"
#include "script/HostTypes.hpp"
#include "script/library/System.hpp"
using namespace fbide::script;

ScriptFile::ScriptFile(std::unique_ptr<std::iostream> stream, const Access access, const std::int64_t size)
: m_stream(std::move(stream))
, m_access(access)
, m_size(size) {}

auto ScriptFile::open(const std::filesystem::path& path, const Access access, const bool isNew) -> std::expected<ScriptFile, std::string> {
    if (isFolder(path)) {
        return std::unexpected("it is a folder");
    }
    constexpr auto kRead = std::ios::binary | std::ios::in;
    constexpr auto kChange = kRead | std::ios::out;
    constexpr auto kReplace = kChange | std::ios::trunc;

    auto stream = std::make_unique<std::fstream>();
    errno = 0;
    if (access == Access::Read) {
        stream->open(path, kRead);
    } else {
        stream->open(path, isNew || !pathExists(path) ? kReplace : kChange);
    }
    if (!stream->is_open()) {
        return std::unexpected(streamError());
    }
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    return ScriptFile { std::move(stream), access, error ? 0 : static_cast<std::int64_t>(size) };
}

auto ScriptFile::fromText(std::string text, const Access access) -> ScriptFile {
    const auto size = static_cast<std::int64_t>(text.size());
    return { std::make_unique<std::stringstream>(std::move(text), std::ios::binary | std::ios::in | std::ios::out), access, size };
}

void ScriptFile::seek(const std::int64_t position) {
    m_position = position;
    m_isMoved = true;
}

void ScriptFile::prepare(const bool isWriting) {
    if (!m_isMoved && m_isWriting == isWriting) {
        return;
    }
    m_stream->clear();
    if (isWriting) {
        m_stream->seekp(m_position);
    } else {
        m_stream->seekg(m_position);
    }
    m_isWriting = isWriting;
    m_isMoved = false;
}

// ---------------------------------------------------------------------------
// Reading
// ---------------------------------------------------------------------------

auto ScriptFile::read(const std::int64_t count) -> std::string {
    prepare(false);
    const auto rest = std::max<std::int64_t>(m_size - m_position, 0);
    std::string text(static_cast<std::size_t>(std::clamp<std::int64_t>(count, 0, rest)), '\0');
    const auto found = m_stream->rdbuf()->sgetn(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<std::size_t>(found));
    m_position += found;
    return text;
}

auto ScriptFile::next() -> std::optional<char> {
    const auto ch = m_stream->rdbuf()->sbumpc();
    if (ch == std::char_traits<char>::eof()) {
        return std::nullopt;
    }
    m_position++;
    return std::char_traits<char>::to_char_type(ch);
}

void ScriptFile::skip(const char ch) {
    if (m_stream->rdbuf()->sgetc() == std::char_traits<char>::to_int_type(ch)) {
        std::ignore = next();
    }
}

auto ScriptFile::readLine(const Call& call) -> std::string {
    prepare(false);
    std::string line;
    while (const auto ch = next()) {
        if (*ch == '\n') {
            break;
        }
        call.append(line, { &*ch, 1 });
    }
    if (line.ends_with('\r')) {
        line.pop_back();
    }
    return line;
}

auto ScriptFile::readField(const Call& call, const bool isText) -> std::string {
    prepare(false);
    const auto isBlank = [](const std::optional<char> character) { return character == ' ' || character == '\t'; };
    const auto isEnd = [&](const std::optional<char> character) {
        if (character == '\r') {
            skip('\n');
        }
        return !character || character == '\n' || character == '\r';
    };

    auto ch = next();
    while (isBlank(ch)) {
        ch = next();
    }
    std::string field;
    bool isQuoted = false;
    while (true) {
        if (isEnd(ch)) {
            return field;
        }
        if (ch == '"' && isQuoted) {
            break;
        }
        if (ch == '"' && field.empty()) {
            isQuoted = true;
        } else if (ch == ',' && !isQuoted) {
            return field;
        } else if (isBlank(ch) && !isText && !isQuoted) {
            break;
        } else {
            call.append(field, { &*ch, 1 });
        }
        ch = next();
    }

    // Skip the comma or line end after a quote or number. Anything else starts
    // the next field.
    do {
        ch = next();
    } while (isBlank(ch));
    if (!isEnd(ch) && ch != ',') {
        seek(m_position - 1);
    }
    return field;
}

// ---------------------------------------------------------------------------
// Writing
// ---------------------------------------------------------------------------

auto ScriptFile::write(const std::string_view text) -> bool {
    prepare(true);
    const auto count = static_cast<std::streamsize>(text.size());
    if (!m_stream->good() || m_stream->rdbuf()->sputn(text.data(), count) != count) {
        return false;
    }
    m_position += count;
    m_size = std::max(m_size, m_position);
    m_column = columnAfter(text, m_column);
    return true;
}

auto ScriptFile::flush() -> bool {
    return !canWrite() || m_stream->flush().good();
}

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/library/Files.hpp"
#include "script/library/System.hpp"
using namespace fbide::script;

auto Files::whyNotFree(const std::int64_t number) const -> std::optional<std::string> {
    if (number < 1 || number > kMaxNumber) {
        return "the number of a file has to be between 1 and 255, not " + std::to_string(number);
    }
    if (const auto it = m_entries.find(number); it != m_entries.end()) {
        return "the number " + std::to_string(number) + " is used by " + quote(it->second.name);
    }
    return std::nullopt;
}

auto Files::freeNumber() const -> std::int64_t {
    for (std::int64_t number = 1; number <= kMaxNumber; number++) {
        if (!m_entries.contains(number)) {
            return number;
        }
    }
    return 0;
}

void Files::add(const std::int64_t number, Entry entry) {
    m_entries.insert_or_assign(number, std::move(entry));
}

auto Files::find(const std::int64_t number) -> Entry* {
    const auto it = m_entries.find(number);
    return it == m_entries.end() ? nullptr : &it->second;
}

auto Files::close(const std::int64_t number) -> Status {
    const auto it = m_entries.find(number);
    if (it == m_entries.end()) {
        return failure("close a file", "no file has the number " + std::to_string(number));
    }
    auto entry = std::move(it->second);
    m_entries.erase(it);
    if (entry.receiver) {
        entry.file.seek(0);
        return entry.receiver(entry.file.read(entry.file.size()));
    }
    return entry.file.flush() ? Status {} : failure("write " + quote(entry.name), streamError());
}

auto Files::closeAll() -> Status {
    Status result;
    while (!m_entries.empty()) {
        if (auto status = close(m_entries.begin()->first); status.isFailure && !result.isFailure) {
            result = std::move(status);
        }
    }
    return result;
}

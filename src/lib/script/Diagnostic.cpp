//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Diagnostic.hpp"
using namespace fbide::script;

namespace {

/// Bytes of the character that `text` starts with, or 0 when it isn't valid.
auto sizeOfFirst(const std::string_view text) -> std::size_t {
    const auto byteAt = [&](const std::size_t index) { return static_cast<unsigned char>(text[index]); };
    const auto first = byteAt(0);
    if (first < 0x80) {
        return 1;
    }
    if (first < 0xC2 || first > 0xF4) {
        return 0;
    }
    const auto size = std::size_t { 2 } + (first >= 0xE0 ? 1 : 0) + (first >= 0xF0 ? 1 : 0);
    if (text.size() < size) {
        return 0;
    }
    for (std::size_t index = 1; index < size; index++) {
        if ((byteAt(index) & 0xC0U) != 0x80U) {
            return 0;
        }
    }
    // Written with more bytes than needed, half of a character of UTF-16, or
    // after the last character of Unicode.
    const auto second = byteAt(1);
    const auto isInvalid = (first == 0xE0 && second < 0xA0) || (first == 0xED && second > 0x9F) || (first == 0xF0 && second < 0x90) || (first == 0xF4 && second > 0x8F);
    return isInvalid ? 0 : size;
}

} // namespace

auto fbide::script::toValidUtf8(std::string text) -> std::string {
    std::string result;
    std::size_t copied = 0;
    for (std::size_t index = 0; index < text.size();) {
        const auto size = sizeOfFirst(std::string_view { text }.substr(index));
        if (size == 0) {
            result.append(text, copied, index - copied).append("\uFFFD");
            copied = index + 1;
        }
        index += std::max<std::size_t>(size, 1);
    }
    return copied == 0 ? std::move(text) : std::move(result.append(text, copied));
}

auto fbide::script::toText(const Diagnostic& diagnostic) -> std::string {
    constexpr std::size_t kMaxCalls = 20; // An endless recursion has thousands.
    const auto& [line, column] = diagnostic.position;
    auto text = diagnostic.origin + "(" + std::to_string(line) + "," + std::to_string(column) + "): error: " + diagnostic.message;
    const auto& calls = diagnostic.calls;
    if (calls.size() < 2) {
        return text;
    }
    for (std::size_t index = 0; index < calls.size(); index++) {
        if (index == kMaxCalls && calls.size() > kMaxCalls + 1) {
            text += "\n    ... " + std::to_string(calls.size() - kMaxCalls - 1) + " more";
            index = calls.size() - 1;
        }
        const auto& call = calls[index];
        text += "\n    in " + (call.procedure.empty() ? "the main program" : call.procedure) + ", line " + std::to_string(call.position.line);
    }
    return text;
}

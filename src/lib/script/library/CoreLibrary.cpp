//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <chrono>
#include <cmath>
#include <ctime>
#include <thread>
#include "script/Environment.hpp"
#include "script/Operators.hpp"
#include "script/Token.hpp"
#include "script/library/CoreParts.hpp"
#include "script/library/Dates.hpp"
#include "script/library/Format.hpp"
#include "script/library/Library.hpp"
#include "script/library/Numbers.hpp"
#include "script/library/System.hpp"
using namespace fbide::script;

namespace {

template<typename T>
using OrError = std::expected<T, std::string>;

/// Longest text that `Space`, `String` and `Replace` make.
constexpr std::int64_t kMaxText = std::int64_t { 256 } * 1024 * 1024;

auto lengthOf(const std::string& text) -> std::int64_t {
    return static_cast<std::int64_t>(text.size());
}

// ---------------------------------------------------------------------------
// Parts of texts. Positions count from 1.
// ---------------------------------------------------------------------------

auto middle(const std::string& text, const std::int64_t start, const std::int64_t length) -> std::string {
    if (start < 1 || start > lengthOf(text)) {
        return {};
    }
    return text.substr(static_cast<std::size_t>(start - 1), length < 0 ? std::string::npos : static_cast<std::size_t>(length));
}

auto find(const std::int64_t start, const std::string& text, const std::string& what) -> std::int64_t {
    if (start < 1 || start > lengthOf(text) || what.empty()) {
        return 0;
    }
    const auto position = text.find(what, static_cast<std::size_t>(start - 1));
    return position == std::string::npos ? 0 : static_cast<std::int64_t>(position) + 1;
}

auto findLast(const std::string& text, const std::string& what, const std::int64_t start) -> std::int64_t {
    if (what.empty() || start < -1 || start == 0 || start > lengthOf(text)) {
        return 0;
    }
    const auto position = text.rfind(what, start == -1 ? std::string::npos : static_cast<std::size_t>(start - 1));
    return position == std::string::npos ? 0 : static_cast<std::int64_t>(position) + 1;
}

auto trimLeft(std::string text, const std::string& what) -> std::string {
    std::size_t start = 0;
    while (!what.empty() && text.compare(start, what.size(), what) == 0) {
        start += what.size();
    }
    return text.erase(0, start);
}

auto trimRight(std::string text, const std::string& what) -> std::string {
    while (!what.empty() && text.ends_with(what)) {
        text.resize(text.size() - what.size());
    }
    return text;
}

// The forms with `Any`, for each character of a set.

auto findAny(const std::int64_t start, const std::string& text, const std::string& set) -> std::int64_t {
    if (start < 1 || start > lengthOf(text)) {
        return 0;
    }
    const auto position = text.find_first_of(set, static_cast<std::size_t>(start - 1));
    return position == std::string::npos ? 0 : static_cast<std::int64_t>(position) + 1;
}

auto findLastAny(const std::string& text, const std::string& set, const std::int64_t start) -> std::int64_t {
    if (start < -1 || start == 0 || start > lengthOf(text)) {
        return 0;
    }
    const auto position = text.find_last_of(set, start == -1 ? std::string::npos : static_cast<std::size_t>(start - 1));
    return position == std::string::npos ? 0 : static_cast<std::int64_t>(position) + 1;
}

auto trimLeftAny(const std::string& text, const std::string& set) -> std::string {
    return text.substr(std::min(text.find_first_not_of(set), text.size()));
}

auto trimRightAny(const std::string& text, const std::string& set) -> std::string {
    return text.substr(0, text.find_last_not_of(set) + 1);
}

/// `Mid(text, start, count) = value`. The length stays the same.
void replaceMiddle(std::string& text, const std::int64_t start, const std::int64_t count, const std::string& value) {
    if (start < 1 || start > lengthOf(text)) {
        return;
    }
    const auto place = static_cast<std::size_t>(start - 1);
    const auto most = std::min(value.size(), text.size() - place);
    const auto size = count < 0 ? most : std::min(most, static_cast<std::size_t>(count));
    text.replace(place, size, value, 0, size);
}

/// Fill `target` with a text at its left or right side. The length stays the same.
void align(std::string& target, const std::string& text, const bool isRight) {
    const auto size = target.size();
    auto shown = text.substr(0, size);
    target = isRight ? std::string(size - shown.size(), ' ') + shown : shown + std::string(size - shown.size(), ' ');
}

auto toUpper(std::string text) -> std::string {
    for (auto& ch : text) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
    }
    return text;
}

auto tooLong(const std::int64_t length) -> std::unexpected<std::string> {
    return std::unexpected("A text with the length " + std::to_string(length) + " is too large");
}

auto repeat(const Call& call, const std::int64_t count, const std::string& text) -> OrError<std::string> {
    if (count > kMaxText) {
        return tooLong(count);
    }
    if (text.empty() || count < 1) {
        return {};
    }
    const auto length = static_cast<std::size_t>(count);
    call.reserve(length);
    return std::string(length, text.front());
}

auto characters(const std::initializer_list<std::int64_t> codes) -> OrError<std::string> {
    std::string text;
    for (const auto code : codes) {
        if (code < 0 || code > 255) {
            return std::unexpected("A character code has to be between 0 and 255, not " + std::to_string(code));
        }
        text += static_cast<char>(code);
    }
    return text;
}

auto replaceAll(const Call& call, const std::string& text, const std::string& what, const std::string& with) -> OrError<std::string> {
    if (what.empty()) {
        return text;
    }
    std::string result;
    std::size_t start = 0;
    const std::string_view all { text };
    for (auto position = text.find(what); position != std::string::npos; position = text.find(what, start)) {
        if (const auto length = result.size() + position - start + with.size(); std::cmp_greater(length, kMaxText)) {
            return tooLong(static_cast<std::int64_t>(length));
        }
        call.append(result, all.substr(start, position - start));
        call.append(result, with);
        start = position + what.size();
    }
    call.append(result, all.substr(start));
    return result;
}

auto split(const Call& call, const std::string& text, const std::string& separator, ArrayEdit<std::string>& parts) -> std::int64_t {
    const auto next = [&](const std::size_t start) { return separator.empty() ? std::string::npos : text.find(separator, start); };
    std::size_t count = 1;
    for (auto position = next(0); position != std::string::npos; position = next(position + separator.size())) {
        count++;
    }
    call.reserve(text.size() + (count * (sizeof(Value) + kBoxMemory<std::string>)));

    std::vector<Value> items;
    items.reserve(count);
    std::size_t start = 0;
    for (auto position = next(0); position != std::string::npos; position = next(start)) {
        items.emplace_back(text.substr(start, position - start));
        start = position + separator.size();
    }
    items.emplace_back(text.substr(start));
    parts.items() = std::move(items);
    return static_cast<std::int64_t>(count);
}

auto join(const Call& call, const ArrayView<std::string>& parts, const std::string& separator) -> OrError<std::string> {
    std::size_t length = 0;
    for (const auto& part : parts.values()) {
        length += part.size() + separator.size();
        if (std::cmp_greater(length, kMaxText)) {
            return tooLong(static_cast<std::int64_t>(length));
        }
    }
    std::string text;
    call.reserve(length);
    text.reserve(length);
    for (const auto& part : parts.values()) {
        text.append(part).append(separator);
    }
    text.resize(text.size() - (text.empty() ? 0 : separator.size()));
    return text;
}

// ---------------------------------------------------------------------------
// Conversion
// ---------------------------------------------------------------------------

/// Digits of a number, without a sign. `bits` for each digit.
auto toDigits(const std::int64_t number, const unsigned bits) -> std::string {
    constexpr std::string_view kDigits = "0123456789ABCDEF";
    auto rest = static_cast<std::uint64_t>(number);
    std::string text;
    do {
        text.insert(text.begin(), kDigits[rest & ((1U << bits) - 1U)]);
        rest >>= bits;
    } while (rest != 0);
    return text;
}

/// The last `count` digits, filled up with zeros. All when `count` isn't positive.
auto lastDigits(std::string digits, const std::int64_t count) -> std::string {
    constexpr std::int64_t kMaxDigits = 64;
    if (count < 1) {
        return digits;
    }
    const auto size = static_cast<std::size_t>(std::min(count, kMaxDigits));
    return digits.size() < size ? digits.insert(0, size - digits.size(), '0') : digits.substr(digits.size() - size);
}

// ---------------------------------------------------------------------------
// System
// ---------------------------------------------------------------------------

auto formatNow(const char* format) -> std::string {
    const auto local = localTime(std::time(nullptr));
    std::array<char, 32> buffer {};
    return { buffer.data(), std::strftime(buffer.data(), buffer.size(), format, &local) };
}

/// Wait, but not longer than until the host cancels the script.
void wait(const Call& call, const std::int64_t milliseconds) {
    using Clock = std::chrono::steady_clock;
    constexpr std::int64_t kLongest = std::int64_t { 1000 } * 60 * 60 * 24 * 365;
    constexpr std::chrono::milliseconds kStep { 20 };
    const auto end = Clock::now() + std::chrono::milliseconds { std::clamp<std::int64_t>(milliseconds, 0, kLongest) };
    while (Clock::now() < end && !call.isCancelled()) {
        std::this_thread::sleep_until(std::min(end, Clock::now() + kStep));
    }
}

/// Set a variable from `NAME=value`, or remove it with `NAME=`.
auto setVariable(Call& call, const std::string& text) -> Status {
    const auto separator = text.find('=');
    if (separator == 0 || separator == std::string::npos || text.contains('\0')) {
        return failure("set the variable " + quote(text), "write it as 'NAME=value'", -1);
    }
    call.state<EnvironmentVariables>().set(text.substr(0, separator), text.substr(separator + 1));
    return {};
}

// ---------------------------------------------------------------------------
// Errors
// ---------------------------------------------------------------------------

/// FreeBASIC's names for the errors from 1 on.
constexpr std::array<std::string_view, 17> kErrors {
    "illegal function call",
    "file not found",
    "file I/O error",
    "out of memory",
    "illegal resume",
    "out of bounds array access",
    "null pointer access",
    "no privileges",
    "\"interrupted\" signal",
    "\"illegal instruction\" signal",
    "\"floating point error\" signal",
    "\"segmentation violation\" signal",
    "\"termination request\" signal",
    "\"abnormal termination\" signal",
    "\"quit request\" signal",
    "return without gosub",
    "end of file",
};

auto raise(const std::int64_t number) -> std::expected<void, Raised> {
    auto message = "Error " + std::to_string(number);
    if (number >= 1 && number <= std::ssize(kErrors)) {
        message += " (" + std::string { kErrors[static_cast<std::size_t>(number - 1)] } + ")";
    }
    return std::unexpected(Raised { .message = std::move(message), .number = number });
}

void addErrors(Environment& env) {
    env.function("Err", {}, [](Call& call) { return call.lastError().number; });
    env.statement("Err =", { "number" }, [](Call& call, const std::int64_t number) { call.lastError().number = number; });
    env.function("Erl", {}, [](Call& call) { return call.lastError().line; });
    env.function("ErrorMessage", {}, [](Call& call) { return call.lastError().message; });
    env.function("Error", { "number" }, &raise);
    env.function("Fail", { "message" }, [](const std::string& message) -> std::expected<void, Raised> {
        return std::unexpected(Raised { .message = message, .isFinal = true });
    });
}

void addText(Environment& env) {
    env.function("Len", { "text" }, &lengthOf);
    env.function("Left", { "text", "count" }, [](const std::string& text, const std::int64_t count) { return middle(text, 1, std::max<std::int64_t>(count, 0)); });
    env.function("Right", { "text", "count" }, [](const std::string& text, const std::int64_t count) {
        return count < 1 ? std::string {} : text.substr(text.size() - std::min(text.size(), static_cast<std::size_t>(count)));
    });
    env.function("Mid", { "text", "start" }, [](const std::string& text, const std::int64_t start) { return middle(text, start, -1); });
    env.function("Mid", { "text", "start", "count" }, &middle);
    env.function("InStr", { "text", "find" }, [](const std::string& text, const std::string& what) { return find(1, text, what); });
    env.function("InStr", { "start", "text", "find" }, &find);
    env.function("InStrRev", { "text", "find", { "start", -1 } }, &findLast);
    env.function("InStr", { "text", "Any find" }, [](const std::string& text, const std::string& set) { return findAny(1, text, set); });
    env.function("InStr", { "start", "text", "Any find" }, &findAny);
    env.function("InStrRev", { "text", "Any find", { "start", -1 } }, &findLastAny);
    env.statement("Mid =", { "text", "start", "count", "value" }, &replaceMiddle);
    env.function("LSet", { "target", "text" }, [](std::string& target, const std::string& text) { align(target, text, false); });
    env.function("RSet", { "target", "text" }, [](std::string& target, const std::string& text) { align(target, text, true); });

    env.function("LCase", { "text" }, [](const std::string& text) { return toLower(text); });
    env.function("UCase", { "text" }, [](const std::string& text) { return toUpper(text); });
    env.function("LTrim", { "text", { "remove", " " } }, [](const std::string& text, const std::string& what) { return trimLeft(text, what); });
    env.function("RTrim", { "text", { "remove", " " } }, [](const std::string& text, const std::string& what) { return trimRight(text, what); });
    env.function("Trim", { "text", { "remove", " " } }, [](const std::string& text, const std::string& what) { return trimRight(trimLeft(text, what), what); });

    env.function("LTrim", { "text", "Any remove" }, &trimLeftAny);
    env.function("RTrim", { "text", "Any remove" }, &trimRightAny);
    env.function("Trim", { "text", "Any remove" }, [](const std::string& text, const std::string& set) { return trimRightAny(trimLeftAny(text, set), set); });

    env.function("Space", { "count" }, [](const Call& call, const std::int64_t count) { return repeat(call, count, " "); });
    env.function("String", { "count", "text" }, &repeat);
    env.function("String", { "count", "code" }, [](const Call& call, const std::int64_t count, const std::int64_t code) {
        return characters({ code }).and_then([&](const std::string& text) { return repeat(call, count, text); });
    });
    env.function("Chr", { "code" }, [](const std::int64_t one) { return characters({ one }); });
    env.function("Chr", { "code1", "code2" }, [](const std::int64_t one, const std::int64_t two) { return characters({ one, two }); });
    env.function("Chr", { "code1", "code2", "code3" }, [](const std::int64_t one, const std::int64_t two, const std::int64_t three) { return characters({ one, two, three }); });
    env.function("Asc", { "text", { "position", 1 } }, [](const std::string& text, const std::int64_t position) -> std::int64_t {
        const auto character = middle(text, position, 1);
        return character.empty() ? 0 : static_cast<unsigned char>(character.front());
    });

    env.function("Replace", { "text", "find", "with" }, &replaceAll);
    env.function("Split", { "text", "separator", "parts" }, &split);
    env.function("Join", { "parts", "separator" }, &join);
    env.function("StartsWith", { "text", "start" }, [](const std::string& text, const std::string& start) { return text.starts_with(start); });
    env.function("EndsWith", { "text", "end" }, [](const std::string& text, const std::string& end) { return text.ends_with(end); });
    env.function("Contains", { "text", "find" }, [](const std::string& text, const std::string& what) { return text.find(what) != std::string::npos; });
}

void addConversion(Environment& env) {
    env.function("Str", { "value" }, [](const std::string& value) { return value; });
    env.function("Str", { "value" }, [](const bool value) { return Value { value }.toText(); });
    env.function("Str", { "value" }, [](const std::int64_t value) { return Value { value }.toText(); });
    env.function("Str", { "value" }, [](const double value) { return Value { value }.toText(); });

    env.function("Val", { "text" }, [](const std::string& text) { return readDouble(text); });
    env.function("ValInt", { "text" }, [](const std::string& text) { return readInteger(text); });
    env.function("ValLng", { "text" }, [](const std::string& text) { return readInteger(text); });

    // Numbers are converted when they are passed, with the usual rules.
    env.function("CInt", { "value" }, [](const std::int64_t value) { return value; });
    env.function("CInt", { "value" }, [](const std::string& text) { return readInteger(text); });
    env.function("CDbl", { "value" }, [](const double value) { return value; });
    env.function("CDbl", { "value" }, [](const std::string& text) { return readDouble(text); });
    env.function("CBool", { "value" }, [](const bool value) { return value; });
    env.function("CBool", { "value" }, [](const std::string& value) { return readBoolean(value); });

    env.function("Format", { "number", { "mask", "" } }, [](const Call& call, const double number, const std::string& mask) {
        constexpr std::size_t kForEach = 100; // Taking it apart needs this for a character.
        call.reserve(mask.size() * kForEach);
        return formatNumber(number, mask);
    });

    const auto addDigits = [&](const char* name, const unsigned bits) {
        env.function(name, { "number", { "digits", 0 } }, [bits](const std::int64_t number, const std::int64_t digits) { return lastDigits(toDigits(number, bits), digits); });
    };
    addDigits("Hex", 4);
    addDigits("Oct", 3);
    addDigits("Bin", 1);
}

void addSystem(Environment& env) {
    env.function("Timer", {}, [] { return std::chrono::duration<double> { std::chrono::steady_clock::now().time_since_epoch() }.count(); });
    env.function("Date", {}, [] { return formatNow("%m-%d-%Y"); });
    env.function("Time", {}, [] { return formatNow("%H:%M:%S"); });
    env.function("Now", {}, [] { return toDateSerial(localTime(std::time(nullptr))); });
    env.function("Sleep", { "milliseconds", { "keyflag", 0 } }, [](const Call& call, const std::int64_t milliseconds, const std::int64_t /* keyFlag */) { wait(call, milliseconds); });
    env.function("Environ", { "name" }, [](Call& call, const std::string& name) { return call.state<EnvironmentVariables>().get(name); });
    env.function("SetEnviron", { "variable" }, &setVariable);
    env.function("OsName", {}, []() -> std::string {
#if defined(_WIN32)
        return "windows";
#elif defined(__APPLE__)
        return "macos";
#else
        return "linux";
#endif
    });
}

} // namespace

void fbide::script::addCoreLibrary(Environment& environment) {
    addText(environment);
    addConversion(environment);
    addMaths(environment);
    addDates(environment);
    addCollections(environment);
    addSystem(environment);
    addErrors(environment);
    environment.setErrAfter({ "Format", "DateValue", "TimeValue", "DateAdd", "DateDiff", "DatePart", "MonthName", "WeekdayName" });
}

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/library/FileStatements.hpp"
#include <bit>
#include "script/Columns.hpp"
#include "script/Environment.hpp"
#include "script/Operators.hpp"
#include "script/Token.hpp"
#include "script/library/Files.hpp"
#include "script/library/Numbers.hpp"
#include "script/library/System.hpp"
using namespace fbide::script;

// Integers and doubles in binary files have the bytes of the memory.
static_assert(std::endian::native == std::endian::little);

namespace {

template<typename T>
using OrError = std::expected<T, std::string>;

// Codes of FreeBASIC for failures.
constexpr std::int64_t kIllegalCall = 1;
constexpr std::int64_t kFileNotFound = 2;
constexpr std::int64_t kFileError = 3;

constexpr std::string_view kByteOrderMark = "\xEF\xBB\xBF";

/// Lines that a script writes to a file end like others on the platform.
#ifdef _WIN32
constexpr std::string_view kLineEnd = "\r\n";
#else
constexpr std::string_view kLineEnd = "\n";
#endif

// ---------------------------------------------------------------------------
// Open and Close
// ---------------------------------------------------------------------------

auto openFile(Call& call, const std::string& path, const std::string& mode, const std::string& access, const std::string& encoding, const std::int64_t number) -> Status {
    const auto action = "open " + quote(path);
    auto& files = call.state<Files>();
    if (const auto reason = files.whyNotFree(number)) {
        return failure(action, *reason, kIllegalCall);
    }
    const auto isUtf8 = toLower(encoding) == "utf8" || toLower(encoding) == "utf-8";
    if (!isUtf8 && toLower(encoding) != "ascii") {
        return failure(action, "the encoding has to be ascii or utf8, not " + quote(encoding), kIllegalCall);
    }

    const auto file = call.resolve(path);
    const auto isBinary = mode == "binary";
    auto kind = ScriptFile::Access::ReadWrite;
    if (mode == "input" || (isBinary && access == "read")) {
        kind = ScriptFile::Access::Read;
    } else if (!isBinary || access == "write") {
        kind = ScriptFile::Access::Write;
    }
    // As in FreeBASIC, a binary file that can only be written starts empty as well.
    auto opened = ScriptFile::open(file, kind, mode == "output" || (isBinary && access == "write"));
    if (!opened && isBinary && access.empty()) {
        opened = ScriptFile::open(file, ScriptFile::Access::Read, false); // It may be read-only.
    }
    if (!opened) {
        return failure(action, opened.error(), kFileNotFound);
    }
    if (mode == "append") {
        opened->seek(opened->size());
    }
    if (isUtf8 && mode == "input" && opened->read(static_cast<std::int64_t>(kByteOrderMark.size())) != kByteOrderMark) {
        return failure(action, "it doesn't start with the byte order mark of utf8", kFileError);
    }
    if (isUtf8 && !isBinary && mode != "input" && opened->size() == 0 && !opened->write(kByteOrderMark)) {
        return failure(action, streamError(), kFileError);
    }
    files.add(number, { .name = path, .file = *std::move(opened), .isBinary = isBinary });
    return {};
}

// ---------------------------------------------------------------------------
// Print # and Write #
// ---------------------------------------------------------------------------

/// Write a value, and what `after` stands for: `;`, `,` or the end of the line.
auto writeItem(Call& call, const std::string_view statement, const std::int64_t number, std::string text, const std::string_view after) -> OrError<void> {
    const auto fail = [&](const std::string& reason) { return std::unexpected("Can't use " + quote(statement) + ": " + reason); };
    auto* entry = call.state<Files>().find(number);
    if (entry == nullptr) {
        return fail(Files::notOpen(number));
    }
    auto& file = entry->file;
    if (!file.canWrite()) {
        return fail(quote(entry->name) + " is open for reading");
    }
    if (after.empty()) {
        text += kLineEnd;
    } else if (after == "," && statement == "Write #") {
        text += ',';
    }
    errno = 0;
    auto isWritten = file.write(text);
    if (after == "," && statement == "Print #") {
        isWritten = isWritten && file.write(spacesAt(file.column()));
    }
    return isWritten ? OrError<void> {} : fail(streamError());
}

template<typename T>
void addWriting(Environment& env) {
    env.statement("Print #", { "number", "value", "after" }, [](Call& call, const std::int64_t number, const T& value, const std::string& after) {
        return writeItem(call, "Print #", number, Value { value }.toPrintText(), after);
    });
    env.statement("Write #", { "number", "value", "after" }, [](Call& call, const std::int64_t number, const T& value, const std::string& after) {
        return writeItem(call, "Write #", number, Value { value }.toWriteText(), after);
    });
}

// ---------------------------------------------------------------------------
// Input # and Line Input #
// ---------------------------------------------------------------------------

/// File to read from.
auto findReadable(Call& call, const std::string_view statement, const std::int64_t number) -> OrError<ScriptFile*> {
    const auto fail = [&](const std::string& reason) { return std::unexpected("Can't use " + quote(statement) + ": " + reason); };
    auto* entry = call.state<Files>().find(number);
    if (entry == nullptr) {
        return fail(Files::notOpen(number));
    }
    return entry->file.canRead() ? OrError<ScriptFile*> { &entry->file } : fail(quote(entry->name) + " is open for writing");
}

void readValue(const Call& call, ScriptFile& file, std::string& value) {
    value = file.readField(call, true);
}

void readValue(const Call& call, ScriptFile& file, std::int64_t& value) {
    const auto field = file.readField(call, false);
    const auto isInteger = field.starts_with('&') || field.find_first_of(".eEdD") == std::string::npos;
    if (isInteger) {
        value = readInteger(field);
    } else {
        const auto number = convert(readDouble(field), BaseType::Integer);
        value = number ? number->as<std::int64_t>() : 0;
    }
}

void readValue(const Call& call, ScriptFile& file, double& value) {
    value = readDouble(file.readField(call, false));
}

void readValue(const Call& call, ScriptFile& file, bool& value) {
    value = readBoolean(file.readField(call, false));
}

template<typename T>
void addInput(Environment& env) {
    env.statement("Input #", { "number", "variable" }, [](Call& call, const std::int64_t number, T& value) -> OrError<void> {
        const auto file = findReadable(call, "Input #", number);
        if (!file) {
            return std::unexpected(file.error());
        }
        readValue(call, **file, value);
        return {};
    });
}

auto readLine(Call& call, const std::int64_t number, std::string& line) -> OrError<void> {
    const auto file = findReadable(call, "Line Input #", number);
    if (!file) {
        return std::unexpected(file.error());
    }
    line = (*file)->readLine(call);
    return {};
}

// ---------------------------------------------------------------------------
// Get, Put and Seek
// ---------------------------------------------------------------------------

/// Bytes of a value as `Put` writes them. `Boolean` has one, `Integer` and
/// `Double` have eight, and a text has those that are in it.
template<typename T>
void addBytes(std::string& bytes, const T& value) {
    if constexpr (std::same_as<T, std::string>) {
        bytes += value;
    } else if constexpr (std::same_as<T, bool>) {
        bytes += value ? '\1' : '\0';
    } else {
        std::array<char, sizeof(T)> buffer {};
        std::memcpy(buffer.data(), &value, sizeof(T));
        bytes.append(buffer.data(), buffer.size());
    }
}
template<typename T>
void addBytes(std::string& bytes, const std::vector<T>& values) {
    for (const T value : values) {
        addBytes(bytes, value);
    }
}

/// The reverse. Takes the bytes from the front.
template<typename T>
void takeBytes(std::string_view& bytes, T& value) {
    if constexpr (std::same_as<T, std::string>) {
        value = bytes.substr(0, value.size());
        bytes.remove_prefix(value.size());
    } else if constexpr (std::same_as<T, bool>) {
        value = bytes.front() != '\0';
        bytes.remove_prefix(1);
    } else {
        std::memcpy(&value, bytes.data(), sizeof(T));
        bytes.remove_prefix(sizeof(T));
    }
}
template<typename T>
void takeBytes(std::string_view& bytes, std::vector<T>& values) {
    for (std::size_t index = 0; index < values.size(); index++) {
        T value {};
        takeBytes(bytes, value);
        values[index] = value;
    }
}

/// Go to a position, which counts from 1. 0 stands for the current one.
auto moveTo(ScriptFile& file, const std::int64_t position, const std::string& action) -> Status {
    if (position < 0) {
        return failure(action, "a position has to be at least 1, not " + std::to_string(position), kIllegalCall);
    }
    if (position > 0) {
        file.seek(position - 1);
    }
    return {};
}

template<typename T>
auto getValue(Call& call, const std::int64_t number, const std::int64_t position, T& value, std::int64_t& bytesRead) -> Status {
    auto* entry = call.state<Files>().find(number);
    if (entry == nullptr) {
        return failure("read bytes", Files::notOpen(number), kIllegalCall);
    }
    const auto action = "read bytes from " + quote(entry->name);
    if (!entry->file.canRead()) {
        return failure(action, "it is open for writing", kFileError);
    }
    if (auto status = moveTo(entry->file, position, action); status.isFailure) {
        return status;
    }
    std::string bytes;
    addBytes(bytes, value); // Only for their number.
    const auto size = bytes.size();
    bytes = entry->file.read(static_cast<std::int64_t>(size));
    bytesRead = static_cast<std::int64_t>(bytes.size());
    bytes.resize(size, '\0');
    std::string_view rest { bytes };
    takeBytes(rest, value);
    return {};
}

template<typename T>
auto putValue(Call& call, const std::int64_t number, const std::int64_t position, const T& value) -> Status {
    auto* entry = call.state<Files>().find(number);
    if (entry == nullptr) {
        return failure("write bytes", Files::notOpen(number), kIllegalCall);
    }
    const auto action = "write bytes to " + quote(entry->name);
    if (!entry->file.canWrite()) {
        return failure(action, "it is open for reading", kFileError);
    }
    if (auto status = moveTo(entry->file, position, action); status.isFailure) {
        return status;
    }
    std::string bytes;
    addBytes(bytes, value);
    errno = 0;
    return entry->file.write(bytes) ? Status {} : failure(action, streamError(), kFileError);
}

template<typename T>
void addTransfer(Environment& env) {
    env.statement("Get", { "number", "position", "variable", { "bytesread", 0 } }, &getValue<T>);
    if constexpr (std::same_as<T, std::string> || detail::IsVector<T>::value) {
        env.statement("Put", { "number", "position", "value" }, &putValue<T>);
    } else {
        // FreeBASIC needs a variable here, as the type of a literal is easy to get wrong.
        env.statement("Put", { "number", "position", "variable" }, [](Call& call, const std::int64_t number, const std::int64_t position, T& value) { return putValue<T>(call, number, position, value); });
    }
}

auto seekFile(Call& call, const std::int64_t number, const std::int64_t position) -> Status {
    auto* entry = call.state<Files>().find(number);
    if (entry == nullptr) {
        return failure("change the position", Files::notOpen(number), kIllegalCall);
    }
    const auto action = "change the position in " + quote(entry->name);
    return moveTo(entry->file, position == 0 ? -1 : position, action);
}

// ---------------------------------------------------------------------------
// Functions
// ---------------------------------------------------------------------------

/// A number about an open file, or 0 when there is none.
template<typename Read>
auto ask(const Read& read) {
    return [read](Call& call, const std::int64_t number) -> std::int64_t {
        const auto* entry = call.state<Files>().find(number);
        if (entry == nullptr) {
            return 0;
        }
        call.lastError().number = 0;
        return read(*entry);
    };
}

void addFunctions(Environment& env) {
    env.function("FreeFile", {}, [](Call& call) { return call.state<Files>().freeNumber(); });
    env.function("Eof", { "number" }, [](Call& call, const std::int64_t number) -> std::int64_t {
        const auto* entry = call.state<Files>().find(number);
        return entry == nullptr || entry->file.isAtEnd() ? -1 : 0;
    });
    env.function("Lof", { "number" }, ask([](const Files::Entry& entry) { return entry.file.size(); }));
    env.function("Seek", { "number" }, ask([](const Files::Entry& entry) { return entry.file.position() + 1; }));
    env.function("Loc", { "number" }, ask([](const Files::Entry& entry) {
        constexpr std::int64_t kBlock = 128; // In text, FreeBASIC counts blocks like old dialects.
        return entry.isBinary ? entry.file.position() : entry.file.position() / kBlock;
    }));
    env.function("Input", { "count", "number" }, [](Call& call, const std::int64_t count, const std::int64_t number) -> OrError<std::string> {
        const auto file = findReadable(call, "Input", number);
        return file ? OrError<std::string> { (*file)->read(count) } : std::unexpected(file.error());
    });
    env.function("Reset", {}, [](Call& call) { return call.state<Files>().closeAll(); });
}

} // namespace

void fbide::script::addFileStatements(Environment& environment) {
    environment.statement("Open", { "path", "mode", "access", "encoding", "number" }, &openFile);
    environment.statement("Close", { "number" }, [](Call& call, const std::int64_t number) { return call.state<Files>().close(number); });
    environment.statement("Close", {}, [](Call& call) { return call.state<Files>().closeAll(); });
    const auto addType = [&]<typename T>(const T& /* type */) {
        addWriting<T>(environment);
        addInput<T>(environment);
        addTransfer<T>(environment);
    };
    addType(std::string {});
    addType(std::int64_t {});
    addType(double {});
    addType(bool {});
    addTransfer<std::vector<std::int64_t>>(environment);
    addTransfer<std::vector<double>>(environment);
    addTransfer<std::vector<bool>>(environment);
    environment.statement("Line Input #", { "number", "variable" }, &readLine);
    environment.statement("Seek #", { "number", "position" }, &seekFile);
    addFunctions(environment);
    environment.setErrAfter({ "Open", "Close", "Print #", "Write #", "Input #", "Line Input #", "Get", "Put", "Seek #", "Input", "Reset" });
}

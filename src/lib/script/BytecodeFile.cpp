//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/BytecodeFile.hpp"
#include "cmake/config.hpp"
#include "script/Bytes.hpp"
using namespace fbide::script;

namespace {

constexpr std::string_view kMark = "FBSC";

/// Raise this when the format, the instructions or what the generator makes of
/// a script changes. Releases of FBIde differ in any case.
constexpr std::string_view kBytecodeVersion = "5";

auto version() -> std::string {
    return std::string { fbide::cmake::project.version } + "/" + std::string { kBytecodeVersion };
}

// ---------------------------------------------------------------------------
// Saving
// ---------------------------------------------------------------------------

class Saver final {
public:
    NO_COPY_AND_MOVE(Saver)

    Saver(const Bytecode& bytecode, const Environment& environment, ByteWriter& writer)
    : m_bytecode(bytecode)
    , m_environment(environment)
    , m_writer(writer) {}

    void save() {
        m_writer.number(m_bytecode.recordTypes.size());
        for (const auto& record : m_bytecode.recordTypes) {
            m_records.emplace(record.get(), m_records.size());
            save(*record);
        }
        saveAll(m_bytecode.types, [&](const auto& type) { save(type); });
        saveAll(m_bytecode.constants, [&](const auto& value) { m_writer.value(value); });
        saveAll(m_bytecode.functions, [&](const auto* function) { save(*function); });
        saveAll(m_bytecode.variables, [&](const auto* variable) { m_writer.text(variable->name); });
        saveAll(m_bytecode.procedures, [&](const auto& procedure) { save(procedure); });
        saveAll(m_bytecode.entryPoints, [&](const auto& entryPoint) {
            m_writer.text(entryPoint.name);
            m_writer.number(entryPoint.procedure);
            saveAll(entryPoint.isByRef, [&](const bool isByRef) { m_writer.byte(isByRef ? 1 : 0); });
        });
    }

private:
    template<typename T, typename F>
    void saveAll(const std::vector<T>& items, const F& saveItem) {
        m_writer.number(items.size());
        std::ranges::for_each(items, saveItem);
    }

    void saveInteger(const std::int64_t value) { m_writer.number(std::bit_cast<std::uint64_t>(value)); }

    void save(const Type& type) {
        m_writer.byte(static_cast<std::uint8_t>(type.base));
        m_writer.byte(static_cast<std::uint8_t>(type.container));
        if (type.base != BaseType::Record) {
            return;
        }
        // One of the host has its name instead of a number.
        const auto it = m_records.find(type.record);
        m_writer.number(it == m_records.end() ? 0 : it->second + 1);
        if (it == m_records.end()) {
            m_writer.text(type.record->name);
        }
    }

    void save(const RecordType& record) {
        m_writer.text(record.name);
        saveInteger(record.weight);
        saveInteger(record.depth);
        saveAll(record.fields, [&](const Field& field) {
            m_writer.text(field.name);
            save(field.type);
            saveInteger(field.lower);
            saveInteger(field.upper);
        });
    }

    /// Its name, whether it is a statement, and the number of the overload.
    void save(const HostFunction& function) {
        const auto isIt = [&](const HostFunction& other) { return &other == &function; };
        const auto* statements = m_environment.findStatement(function.name);
        const auto isStatement = statements != nullptr && std::ranges::any_of(*statements, isIt);
        const auto& overloads = isStatement ? *statements : std::get<std::vector<HostFunction>>(*m_environment.find(function.name));
        m_writer.text(function.name);
        m_writer.byte(isStatement ? 1 : 0);
        m_writer.number(static_cast<std::uint64_t>(std::ranges::find_if(overloads, isIt) - overloads.begin()));
    }

    void save(const CompiledProcedure& procedure) {
        m_writer.text(procedure.name);
        m_writer.number(procedure.values);
        m_writer.number(procedure.references);
        m_writer.number(procedure.slots);
        m_writer.byte(procedure.isFunction ? 1 : 0);
        saveAll(procedure.instructions, [&](const Instruction& instruction) {
            m_writer.byte(static_cast<std::uint8_t>(instruction.opcode));
            m_writer.number(instruction.a);
            m_writer.number(instruction.b);
        });
        for (const auto& position : procedure.positions) {
            m_writer.number(static_cast<std::uint32_t>(position.line));
            m_writer.number(static_cast<std::uint32_t>(position.column));
        }
    }

    const Bytecode& m_bytecode;
    const Environment& m_environment;
    ByteWriter& m_writer;
    std::map<const RecordType*, std::size_t> m_records; ///< Their numbers.
};

// ---------------------------------------------------------------------------
// Loading
// ---------------------------------------------------------------------------

using Damaged = ByteReader::Damaged;

class Loader final {
public:
    NO_COPY_AND_MOVE(Loader)

    Loader(ByteReader& reader, const Environment& environment)
    : m_reader(reader)
    , m_environment(environment) {}

    [[nodiscard]] auto load() -> Bytecode {
        const auto recordCount = m_reader.count();
        for (std::size_t index = 0; index < recordCount; index++) {
            // Fields only use records before their own.
            m_bytecode.recordTypes.push_back(std::make_unique<RecordType>(loadRecord()));
        }
        loadAll(m_bytecode.types, [&] { return loadType(); });
        loadAll(m_bytecode.constants, [&] { return m_reader.value(); });
        loadAll(m_bytecode.functions, [&] { return loadFunction(); });
        loadAll(m_bytecode.variables, [&] { return loadVariable(); });
        loadAll(m_bytecode.procedures, [&] { return loadProcedure(); });
        loadAll(m_bytecode.entryPoints, [&] { return loadEntryPoint(); });
        if (m_bytecode.procedures.empty() || !m_reader.remaining().empty()) {
            throw Damaged {};
        }
        return std::move(m_bytecode);
    }

private:
    template<typename T, typename F>
    void loadAll(std::vector<T>& items, const F& loadItem) {
        const auto count = m_reader.count();
        items.reserve(count);
        for (std::size_t index = 0; index < count; index++) {
            items.push_back(loadItem());
        }
    }

    [[nodiscard]] auto loadInteger() -> std::int64_t { return std::bit_cast<std::int64_t>(m_reader.number<std::uint64_t>()); }

    [[nodiscard]] auto loadType() -> Type {
        Type type { .base = static_cast<BaseType>(m_reader.byte()) };
        type.container = static_cast<Container>(m_reader.byte());
        if (type.base == BaseType::Record) {
            const auto number = m_reader.number<std::size_t>();
            if (number > m_bytecode.recordTypes.size()) {
                throw Damaged {};
            }
            if (number > 0) {
                type.record = m_bytecode.recordTypes[number - 1].get();
            } else if (const auto* host = m_environment.findType(m_reader.text()); host != nullptr && host->record != nullptr) {
                type.record = host->record;
            } else {
                throw Damaged {};
            }
        }
        return type;
    }

    [[nodiscard]] auto loadRecord() -> RecordType {
        RecordType record { .name = m_reader.text() };
        record.weight = loadInteger();
        record.depth = static_cast<int>(loadInteger());
        loadAll(record.fields, [&] {
            Field field { .name = m_reader.text() };
            field.type = loadType();
            field.lower = loadInteger();
            field.upper = loadInteger();
            return field;
        });
        return record;
    }

    [[nodiscard]] auto loadFunction() -> const HostFunction* {
        const auto name = m_reader.text();
        const auto isStatement = m_reader.byte() != 0;
        const auto index = m_reader.number<std::size_t>();
        const auto* overloads = isStatement ? m_environment.findStatement(name) : findEntry<std::vector<HostFunction>>(name);
        if (overloads == nullptr || index >= overloads->size()) {
            throw Damaged {};
        }
        return &(*overloads)[index];
    }

    [[nodiscard]] auto loadVariable() -> const HostVariable* {
        const auto* variable = findEntry<HostVariable>(m_reader.text());
        if (variable == nullptr) {
            throw Damaged {};
        }
        return variable;
    }

    template<typename T>
    [[nodiscard]] auto findEntry(const std::string& name) const -> const T* {
        const auto* entry = m_environment.find(name);
        return entry == nullptr ? nullptr : std::get_if<T>(entry);
    }

    [[nodiscard]] auto loadProcedure() -> CompiledProcedure {
        CompiledProcedure procedure { .name = m_reader.text(), .instructions = {}, .positions = {} };
        procedure.values = m_reader.number<std::size_t>();
        procedure.references = m_reader.number<std::size_t>();
        procedure.slots = m_reader.number<std::size_t>();
        procedure.isFunction = m_reader.byte() != 0;
        loadAll(procedure.instructions, [&] {
            Instruction instruction { .opcode = static_cast<Opcode>(m_reader.byte()) };
            instruction.a = m_reader.number<std::uint32_t>();
            instruction.b = m_reader.number<std::uint32_t>();
            return instruction;
        });
        procedure.positions.reserve(procedure.instructions.size());
        for (std::size_t index = 0; index < procedure.instructions.size(); index++) {
            const auto line = static_cast<int>(m_reader.number<std::uint32_t>());
            const auto column = static_cast<int>(m_reader.number<std::uint32_t>());
            procedure.positions.push_back({ .line = line, .column = column });
        }
        return procedure;
    }

    [[nodiscard]] auto loadEntryPoint() -> EntryPoint {
        EntryPoint entryPoint { .name = m_reader.text() };
        entryPoint.procedure = m_reader.number<std::size_t>();
        loadAll(entryPoint.isByRef, [&] { return m_reader.byte() != 0; });
        const auto* wanted = m_environment.findProcedure(entryPoint.name);
        if (wanted == nullptr || wanted->signature.parameters.size() != entryPoint.isByRef.size() || entryPoint.procedure >= m_bytecode.procedures.size()) {
            throw Damaged {};
        }
        return entryPoint;
    }

    ByteReader& m_reader;
    const Environment& m_environment;
    Bytecode m_bytecode;
};

} // namespace

auto fbide::script::saveBytecode(const Bytecode& bytecode, const std::uint64_t sourceHash, const Environment& environment) -> std::string {
    ByteWriter content;
    content.number(sourceHash);
    content.number(environment.fingerprint());
    Saver { bytecode, environment, content }.save();

    ByteWriter file;
    file.text(version());
    file.number(hashOf(content.bytes()));
    return std::string { kMark } + file.bytes() + content.bytes();
}

auto fbide::script::loadBytecode(const std::string_view bytes, const std::uint64_t sourceHash, const Environment& environment) -> std::expected<Bytecode, LoadError> {
    if (!bytes.starts_with(kMark)) {
        return std::unexpected(LoadError::Damaged);
    }
    try {
        ByteReader reader { bytes.substr(kMark.size()) };
        if (reader.text() != version()) {
            return std::unexpected(LoadError::OtherVersion);
        }
        if (const auto checksum = reader.number<std::uint64_t>(); checksum != hashOf(reader.remaining())) {
            return std::unexpected(LoadError::Damaged);
        }
        if (reader.number<std::uint64_t>() != sourceHash) {
            return std::unexpected(LoadError::OtherSource);
        }
        if (reader.number<std::uint64_t>() != environment.fingerprint()) {
            return std::unexpected(LoadError::OtherEnvironment);
        }
        return Loader { reader, environment }.load();
    } catch (const Damaged&) {
        return std::unexpected(LoadError::Damaged);
    }
}

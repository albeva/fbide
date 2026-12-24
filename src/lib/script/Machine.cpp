//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Machine.hpp"
#include <cassert>
#include <new>
#include "script/Columns.hpp"
#include "script/Operators.hpp"
using namespace fbide::script;

namespace {

/// Most calls inside each other. They only use memory, but an endless recursion
/// should end soon.
constexpr std::size_t kMaxCalls = 10'000;

/// FreeBASIC's number for an error, as `Err` gives it.
auto numberOf(const ErrorCode code) -> std::int64_t {
    switch (code) {
    case ErrorCode::OutOfMemory:
    case ErrorCode::MemoryLimit:
    case ErrorCode::TooManyCalls:
        return 4;
    case ErrorCode::IndexOutOfBounds:
        return 6;
    case ErrorCode::DivisionByZero:
        return 11;
    default:
        return 1; // Illegal function call
    }
}

/// Doesn't fail, not even when the current folder of the process is gone.
auto startFolder(const std::filesystem::path& folder) -> std::filesystem::path {
    std::error_code error;
    return std::filesystem::absolute(folder.empty() ? "." : folder, error).lexically_normal();
}

/// Bytes of the values in a new record.
auto memoryOfDefault(const Type& type) -> std::size_t {
    return type.record == nullptr || type.isContainer() ? 0 : static_cast<std::size_t>(type.record->weight) * sizeof(Value);
}

/// Below a procedure that the host calls. Its variables are the arguments by reference.
auto hostFrame(const std::size_t slots) -> CompiledProcedure {
    return { .name = {}, .instructions = { { .opcode = Opcode::Finish } }, .positions = { Position {} }, .slots = slots };
}

} // namespace

Machine::Machine(const Bytecode& bytecode, const RunOptions& options)
: m_bytecode(bytecode)
, m_timeLimit(options.timeLimit)
, m_memoryLimit(options.memoryLimit)
, m_allowed(options.memoryLimit)
, m_call(startFolder(options.folder), options.print, options.cancelled, options.memoryLimit) {}

auto Machine::run() -> RunResult {
    auto result = attempt([&] {
        enter(m_bytecode.procedures.front());
        return execute();
    });
    if (result.isCancelled || result.error) {
        m_isOver = true;
        m_call.dropStates();
    }
    m_handler.reset(); // It is in code that has ended.
    return result;
}

auto Machine::call(const EntryPoint& entryPoint, const std::span<Value> arguments, Value& result) -> RunResult {
    const auto& procedure = m_bytecode.procedures[entryPoint.procedure];
    const auto host = hostFrame(procedure.references);
    const auto values = m_values.size();
    const auto isByRef = [&](const Value& argument) { return entryPoint.isByRef[static_cast<std::size_t>(&argument - arguments.data())]; };

    m_hostFrames = 2;
    auto run = attempt([&] {
        m_frames.push_back({ .procedure = &host, .next = 0, .values = values, .references = m_references.size() });
        for (const auto& argument : arguments | std::views::filter(isByRef)) {
            refer(m_values.size());
            push(argument);
        }
        for (const auto& argument : arguments | std::views::filter(std::not_fn(isByRef))) {
            push(argument);
        }
        enter(procedure);
        return execute();
    });
    if (!m_isOver && !run.error && !run.isCancelled) {
        if (procedure.isFunction) {
            result = pop();
        }
        for (auto& argument : arguments | std::views::reverse | std::views::filter(isByRef)) {
            argument = pop();
        }
    }
    m_hostFrames = 0;
    m_frames.resize(1);
    m_values.resize(values);
    removeReferences(m_references.size());
    m_handler.reset();
    m_savedHandlers.clear();
    return run;
}

auto Machine::finish() -> RunResult {
    m_isOver = true;
    auto result = attempt([&]() -> std::optional<int> {
        if (auto status = m_call.finish(); status.isFailure) {
            fail(ErrorCode::IgnoredFailure, std::move(status.message));
        }
        checkCancelled(true);
        return {};
    });
    m_call.dropStates();
    return result;
}

template<typename Action>
auto Machine::attempt(const Action& action) -> RunResult {
    startClock();
    try {
        std::optional<int> exitCode;
        auto failure = failureOf([&] { exitCode = action(); });
        for (bool isHandled = true; failure && isHandled;) {
            auto next = failureOf([&] {
                isHandled = handle(*failure);
                if (isHandled) {
                    exitCode = execute();
                }
            });
            if (isHandled) {
                failure = std::move(next);
            }
        }
        if (failure) {
            return failed(*std::move(failure));
        }
        m_isOver = m_isOver || exitCode;
        return { .exitCode = exitCode.value_or(EXIT_SUCCESS) };
    } catch (const Cancelled&) {
        return { .exitCode = EXIT_FAILURE, .isCancelled = true };
    }
}

void Machine::fail(const ErrorCode code, std::string message) {
    throw Failure { .code = code, .message = std::move(message), .number = numberOf(code) };
}

template<typename Action>
auto Machine::failureOf(const Action& action) const -> std::optional<Failure> {
    const auto make = [](const ErrorCode code, std::string message) { return Failure { .code = code, .message = std::move(message), .number = numberOf(code) }; };
    try {
        action();
        return std::nullopt;
    } catch (Failure& failure) {
        return std::move(failure);
    } catch (const OverMemoryLimit&) {
        return tooMuchMemory();
    } catch (const std::bad_alloc&) {
        return make(ErrorCode::OutOfMemory, "Not enough memory");
    } catch (const std::exception& exception) {
        return make(ErrorCode::HostError, exception.what());
    }
}

auto Machine::handle(Failure& failure) -> bool {
    if (!m_handler || failure.isFinal) {
        return false;
    }
    checkCancelled(true); // The handler can fail again and again.
    m_call.lastError() = { .number = failure.number, .line = m_frames.back().position().line, .message = std::move(failure.message) };

    m_frames.resize(m_handler->frame + 1);
    assert(m_savedHandlers.empty() || m_savedHandlers.back().frame < m_frames.size()); // The end of each procedure gives back an older handler.
    auto& frame = m_frames.back();
    m_values.resize(frame.values + frame.procedure->slots);
    removeReferences(m_references.size() - frame.references - frame.procedure->references);
    frame.next = m_handler->target;
    return true;
}

template<typename T>
auto Machine::orFail(std::expected<T, ErrorCode>&& result) -> T {
    if (!result) {
        fail(result.error(), describe(result.error()));
    }
    return *std::move(result);
}

auto Machine::failed(Failure failure) const -> RunResult {
    Diagnostic error { .code = failure.code, .position = {}, .message = std::move(failure.message) };
    for (const auto& frame : m_frames | std::views::drop(m_hostFrames) | std::views::reverse) {
        error.calls.push_back({ .procedure = frame.procedure->name, .position = frame.position() });
    }
    if (!error.calls.empty()) {
        error.position = error.calls.front().position;
    }
    return { .exitCode = EXIT_FAILURE, .error = std::move(error) };
}

// ---------------------------------------------------------------------------
// Limits
// ---------------------------------------------------------------------------

void Machine::startClock() {
    if (m_timeLimit > std::chrono::milliseconds::zero()) {
        m_call.setEnd(Call::Clock::now() + m_timeLimit);
    }
}

void Machine::checkCancelled(const bool isExact) {
    constexpr unsigned kChecks = 64;
    if (m_call.isCancelledByHost()) {
        throw Cancelled {};
    }
    if ((isExact || ++m_checks % kChecks == 0) && m_call.isLate()) {
        throw Failure { .code = ErrorCode::TimeLimit, .message = "The script took more than " + std::to_string(m_timeLimit.count()) + " ms", .number = numberOf(ErrorCode::TimeLimit), .isFinal = true };
    }
}

void Machine::reserveText(const Value& value, const std::size_t added) {
    if (m_memoryLimit == 0) {
        return;
    }
    const auto& text = value.as<std::string>();
    const auto size = text.size() + added;
    if (value.isShared() || size > text.capacity()) {
        reserve(size + size / 2); // As strings grow in advance.
    }
}

void Machine::reserveArray(const Array& array, const std::int64_t lower, const std::int64_t upper) {
    if (m_memoryLimit == 0 || upper < lower || !checkBounds(array.element, lower, upper)) {
        return;
    }
    const auto count = static_cast<std::size_t>(upper - lower) + 1;
    reserve((count - std::min(count, array.items.size())) * sizeof(Value) + memoryOfDefault(array.element));
}

auto Machine::tooMuchMemory() const -> Failure {
    constexpr std::size_t kMegabyte = 1024 * 1024;
    const auto limit = m_memoryLimit < kMegabyte ? std::to_string(m_memoryLimit) + " bytes" : std::to_string(m_memoryLimit / kMegabyte) + " MB";
    return { .code = ErrorCode::MemoryLimit, .message = "The script used more than " + limit + " of memory", .number = numberOf(ErrorCode::MemoryLimit), .isFinal = true };
}

void Machine::checkMemory(const std::size_t bytes) {
    constexpr std::size_t kPart = 8;
    const auto used = memoryOf(m_values);
    if (used + bytes > m_memoryLimit) {
        throw OverMemoryLimit {};
    }
    m_grown = bytes;
    m_allowed = bytes + std::max(m_memoryLimit - used - bytes, m_memoryLimit / kPart);
}

// ---------------------------------------------------------------------------
// Execution
// ---------------------------------------------------------------------------

auto Machine::execute() -> std::optional<int> {
    while (true) {
        auto& frame = m_frames.back();
        const auto& instruction = frame.procedure->instructions[frame.next++];
        const std::size_t a = instruction.a;

        switch (instruction.opcode) {
        case Opcode::PushConstant:
            pushCopy(m_bytecode.constants[a]);
            break;
        case Opcode::PushDefault:
            reserve(memoryOfDefault(m_bytecode.types[a]));
            push(Value::defaultOf(m_bytecode.types[a]));
            break;
        case Opcode::Pop:
            m_values.pop_back();
            break;
        case Opcode::Swap:
            std::swap(m_values.back(), m_values[m_values.size() - 2]);
            break;

        case Opcode::LoadLocal:
            pushCopy(local(a));
            break;
        case Opcode::StoreLocal:
            store(local(a));
            break;
        case Opcode::LoadShared:
            pushCopy(m_values[a]);
            break;
        case Opcode::StoreShared:
            store(m_values[a]);
            break;

        case Opcode::ReferLocal:
            refer(frame.values + a);
            break;
        case Opcode::ReferShared:
            refer(a);
            break;
        case Opcode::ReferParameter:
            referParameter(a);
            break;
        case Opcode::ReferElement:
            addStep({ .kind = StepKind::Element, .index = popInteger() });
            break;
        case Opcode::ReferField:
            addStep({ .kind = StepKind::Field, .index = static_cast<std::int64_t>(a) });
            break;
        case Opcode::ReferEntry:
            m_keys.push_back(pop());
            addStep({ .kind = StepKind::Entry, .index = std::ssize(m_keys) - 1 });
            break;
        case Opcode::CheckReference:
            std::ignore = look(m_references.back());
            break;
        case Opcode::PeekReference:
            pushCopy(a != 0 ? change(m_references.back()) : look(m_references.back()));
            break;
        case Opcode::LoadReference:
            pushCopy(takeSource());
            break;
        case Opcode::StoreReference:
            store(takeTarget());
            break;
        case Opcode::AppendReference: {
            const auto text = pop();
            auto& target = takeTarget();
            reserveText(target, text.as<std::string>().size());
            target.change<std::string>() += text.as<std::string>();
            break;
        }
        case Opcode::ReDimReference: {
            const auto upper = popInteger();
            const auto lower = popInteger();
            auto& array = takeTarget();
            if (a == 0) {
                array = Value::defaultOf(array.type()); // Rather than copying a shared one, to drop its elements.
            }
            reserveCopy(array);
            reserveArray(array.as<Array>(), lower, upper);
            if (const auto result = array.change<Array>().resize(lower, upper, true); !result) {
                fail(ErrorCode::InvalidBounds, result.error());
            }
            m_call.lastError().number = 0;
            break;
        }
        case Opcode::EraseReference: {
            auto& array = takeTarget();
            array = Value::defaultOf(array.type());
            m_call.lastError().number = 0;
            break;
        }
        case Opcode::EraseEntry:
            eraseEntry(pop());
            break;
        case Opcode::SwapReferences:
            swapReferences();
            break;
        case Opcode::BoundOfReference: {
            const auto& array = takeSource().as<Array>();
            push(a != 0 ? array.upper() : array.lower);
            break;
        }

        case Opcode::MakeArray: {
            const auto upper = popInteger();
            const auto lower = popInteger();
            Array array { .element = m_bytecode.types[a], .lower = 0, .items = {} };
            reserveArray(array, lower, upper);
            if (const auto result = array.resize(lower, upper, false); !result) {
                fail(ErrorCode::InvalidBounds, result.error());
            }
            if (instruction.b > array.items.size()) {
                fail(ErrorCode::InvalidBounds, "The list has more values than the array");
            }
            push(std::move(array));
            break;
        }
        case Opcode::SetItem: {
            auto value = pop();
            m_values.back().change<Array>().items[a] = std::move(value);
            break;
        }

        case Opcode::Unary:
            m_values.back() = apply(static_cast<UnaryOperator>(a), m_values.back());
            break;
        case Opcode::Binary: {
            auto& left = m_values[m_values.size() - 2];
            const auto& right = m_values.back();
            const auto op = static_cast<BinaryOperator>(a);
            if (left.is<std::int64_t>()) {
                left.change<std::int64_t>() = orFail(apply(op, left.as<std::int64_t>(), right.as<std::int64_t>())); // In place, as it is by far the most common.
            } else if (left.is<std::string>() && (op == BinaryOperator::Concat || op == BinaryOperator::Add)) {
                reserveText(left, right.as<std::string>().size());
                left.change<std::string>() += right.as<std::string>(); // In place, so that `a & b & c` makes one text.
            } else {
                left = orFail(apply(op, left, right));
            }
            m_values.pop_back();
            break;
        }
        case Opcode::Convert:
            m_values.back() = orFail(convert(m_values.back(), static_cast<BaseType>(a)));
            break;

        case Opcode::Jump:
            jump(a);
            break;
        case Opcode::JumpIfTrue:
            if (popBoolean()) {
                jump(a);
            }
            break;
        case Opcode::JumpIfFalse:
            if (!popBoolean()) {
                jump(a);
            }
            break;
        case Opcode::ForTest:
            m_values.back() = hasRound(m_values.back(), instruction.b);
            break;
        case Opcode::ForStep:
            stepCounter(instruction.b);
            break;
        case Opcode::Call:
            enter(m_bytecode.procedures[a]);
            break;
        case Opcode::Return:
            leave();
            break;
        case Opcode::Finish:
            assert(m_frames.size() > 1 || isStatementEnd());
            return std::nullopt;
        case Opcode::End: {
            const auto code = popInteger();
            assert(m_frames.size() > 1 || isStatementEnd());
            return exitCodeOf(code);
        }
        case Opcode::SetHandler:
            setHandler(Handler { .frame = m_frames.size() - 1, .target = a }, instruction.b != 0);
            break;
        case Opcode::ClearHandler:
            setHandler(std::nullopt, instruction.b != 0);
            break;

        case Opcode::CallHost:
            callHost(*m_bytecode.functions[a], instruction.b != 0);
            break;
        case Opcode::LoadHost:
            push(m_bytecode.variables[a]->get());
            if (m_memoryLimit != 0) {
                noteGrowth(memoryOf(std::span { m_values }.last(1)));
            }
            break;
        case Opcode::StoreHost:
            m_bytecode.variables[a]->set(pop());
            break;

        case Opcode::PrintValue:
            print(pop().toPrintText());
            break;
        case Opcode::PrintColumn:
            print(spacesAt(m_call.column()));
            break;
        case Opcode::PrintLine:
            print("\n");
            break;
        case Opcode::WriteValue:
            print(pop().toWriteText());
            break;
        case Opcode::WriteComma:
            print(",");
            break;
        }
    }
}

void Machine::enter(const CompiledProcedure& procedure) {
    checkCancelled();
    if (m_frames.size() > kMaxCalls) {
        fail(ErrorCode::TooManyCalls, "Too many nested calls");
    }
    reserve(procedure.slots * sizeof(Value));
    const auto values = m_values.size() - procedure.values;
    m_values.resize(values + procedure.slots);
    m_frames.push_back({ .procedure = &procedure, .next = 0, .values = values, .references = m_references.size() - procedure.references });
}

void Machine::leave() {
    assert(isStatementEnd());
    restoreHandler();
    const auto frame = m_frames.back();
    auto result = frame.procedure->isFunction ? std::move(m_values[frame.values + frame.procedure->values]) : Value {};
    m_values.resize(frame.values);
    removeReferences(m_references.size() - frame.references);
    m_frames.pop_back();
    if (frame.procedure->isFunction) {
        push(std::move(result));
    }
}

auto Machine::isStatementEnd() const -> bool {
    const auto& frame = m_frames.back();
    return m_values.size() == frame.values + frame.procedure->slots && m_references.size() == frame.references + frame.procedure->references;
}

auto Machine::invokeOnVariable(const HostFunction& function, const std::span<Value> arguments) -> HostResult {
    const auto index = std::ranges::find_if(function.signature.parameters, &Parameter::isByRef) - function.signature.parameters.begin();
    const auto giveBack = [&] { change(m_references.back()) = arguments[static_cast<std::size_t>(index)]; };
    change(m_references.back()) = {};
    try {
        auto result = function.invoke(m_call, arguments);
        giveBack();
        return result;
    } catch (...) {
        giveBack();
        throw;
    }
}

void Machine::callHost(const HostFunction& function, const bool ignoresResult) {
    const auto& parameters = function.signature.parameters;
    const auto first = m_values.size() - parameters.size();
    const auto arguments = std::span { m_values }.subspan(first);
    const auto count = static_cast<std::size_t>(std::ranges::count_if(parameters, &Parameter::isByRef));
    const auto before = m_memoryLimit == 0 ? std::vector<Content> {} : contentsOf(arguments);

    auto result = count == 1 ? invokeOnVariable(function, arguments) : function.invoke(m_call, arguments);
    if (count > 1) {
        auto reference = m_references.size() - count;
        for (std::size_t index = 0; index < parameters.size(); index++) {
            if (parameters[index].isByRef) {
                change(m_references[reference]) = arguments[index];
                reference++;
            }
        }
    }
    checkCancelled(true);
    if (m_memoryLimit != 0) {
        noteGrowth(growthSince(before, arguments) + memoryOf(std::span { &result.value, 1 }));
    }
    removeReferences(count);
    m_values.resize(first);

    if (function.setsErr) {
        m_call.lastError().number = result.number;
    }
    if (result.kind != HostResult::Kind::Success && result.message.empty()) {
        result.message = function.name + " failed with the status " + std::to_string(result.number);
    }
    if (result.kind == HostResult::Kind::Error || result.kind == HostResult::Kind::Stop) {
        throw Failure { .code = ErrorCode::HostError, .message = std::move(result.message), .number = result.number, .isFinal = result.kind == HostResult::Kind::Stop };
    }
    if (!ignoresResult) {
        push(std::move(result.value));
        if (result.kind == HostResult::Kind::Failure) {
            m_call.lastError().message = std::move(result.message);
        }
    } else if (result.kind == HostResult::Kind::Failure) {
        throw Failure { .code = ErrorCode::IgnoredFailure, .message = std::move(result.message), .number = result.number };
    }
}

auto Machine::contentsOf(const std::span<const Value> values) -> std::vector<Content> {
    std::vector<Content> contents;
    std::ranges::transform(values, std::back_inserter(contents), [](const Value& value) { return Content { .place = value.content(), .bytes = shallowMemoryOf(value) }; });
    return contents;
}

auto Machine::growthSince(const std::vector<Content>& before, const std::span<const Value> values) -> std::size_t {
    std::size_t growth = 0;
    for (std::size_t index = 0; index < values.size(); index++) {
        if (values[index].content() != before[index].place) {
            growth += memoryOf(values.subspan(index, 1));
        } else {
            // Changed in place. Counting all elements would take too long, for example to add one.
            growth += std::max(shallowMemoryOf(values[index]), before[index].bytes) - before[index].bytes;
        }
    }
    return growth;
}

void Machine::setHandler(const std::optional<Handler> handler, const bool isLocal) {
    const auto frame = m_frames.size() - 1;
    if (frame > 0) { // Nothing is left to give back at the end of the main program.
        if (m_savedHandlers.empty() || m_savedHandlers.back().frame != frame) {
            m_savedHandlers.push_back({ .frame = frame, .before = m_handler });
        }
        if (auto& saved = m_savedHandlers.back(); isLocal && !saved.local) {
            saved.local = m_handler;
        }
    }
    m_handler = handler;
}

void Machine::restoreHandler() {
    const auto frame = m_frames.size() - 1;
    if (m_savedHandlers.empty() || m_savedHandlers.back().frame != frame) {
        return;
    }
    const auto saved = m_savedHandlers.back();
    m_savedHandlers.pop_back();
    if (saved.local) {
        m_handler = *saved.local;
    }
    if (m_handler && m_handler->frame == frame) {
        m_handler = saved.before; // Never one of a procedure that has ended.
    }
}

void Machine::print(const std::string_view text) {
    m_call.print(text);
    m_call.lastError().number = 0;
}

void Machine::jump(const std::size_t target) {
    auto& next = m_frames.back().next;
    if (target < next) {
        checkCancelled(); // Each round of a loop gets here.
    }
    next = target;
}

auto Machine::exitCodeOf(const std::int64_t code) -> int {
    constexpr std::int64_t kMaxExitCode = 255;
    if (code < 0 || code > kMaxExitCode) {
        fail(ErrorCode::NumberOutOfRange, "The exit code has to be between 0 and 255, not " + std::to_string(code));
    }
    return static_cast<int>(code);
}

auto Machine::pop() -> Value {
    auto value = std::move(m_values.back());
    m_values.pop_back();
    return value;
}

// ---------------------------------------------------------------------------
// References
// ---------------------------------------------------------------------------

void Machine::refer(const std::size_t slot) {
    m_references.push_back({ .slot = slot, .firstStep = m_steps.size(), .stepCount = 0, .firstKey = m_keys.size() });
}

void Machine::referParameter(const std::size_t parameter) {
    const auto source = m_references[m_frames.back().references + parameter];
    refer(source.slot);
    for (std::size_t index = 0; index < source.stepCount; index++) {
        addStep(Step { m_steps[source.firstStep + index] });
    }
}

void Machine::addStep(const Step step) {
    m_steps.push_back(step);
    m_references.back().stepCount++;
}

auto Machine::look(const Reference& reference) const -> const Value& {
    const auto* value = &m_values[reference.slot];
    for (const auto& step : stepsOf(reference)) {
        switch (step.kind) {
        case StepKind::Field:
            value = &value->as<Record>().fields[static_cast<std::size_t>(step.index)];
            break;
        case StepKind::Element: {
            const auto& array = value->as<Array>();
            value = &array.items[placeOf(array, step.index)];
            break;
        }
        case StepKind::Entry:
            value = &entryOf(value->as<Dictionary>(), m_keys[static_cast<std::size_t>(step.index)].as<std::string>());
            break;
        }
    }
    return *value;
}

auto Machine::entryOf(const Dictionary& dictionary, const std::string& key) -> const Value& {
    const auto it = dictionary.entries.find(key);
    if (it == dictionary.entries.end()) {
        fail(ErrorCode::IndexOutOfBounds, "The dictionary has no " + quote(key));
    }
    return it->second;
}

auto Machine::change(const Reference& reference) -> Value& {
    auto* value = &m_values[reference.slot];
    for (const auto& step : stepsOf(reference)) {
        switch (step.kind) {
        case StepKind::Field:
            reserveCopy(*value);
            value = &value->change<Record>().fields[static_cast<std::size_t>(step.index)];
            break;
        case StepKind::Element: {
            const auto place = placeOf(value->as<Array>(), step.index);
            reserveCopy(*value);
            value = &value->change<Array>().items[place];
            break;
        }
        case StepKind::Entry:
            reserveCopy(*value);
            value = &changeEntry(value->change<Dictionary>(), m_keys[static_cast<std::size_t>(step.index)].as<std::string>());
            break;
        }
    }
    return *value;
}

auto Machine::changeEntry(Dictionary& dictionary, const std::string& key) -> Value& {
    auto it = dictionary.entries.find(key);
    if (it == dictionary.entries.end()) {
        constexpr std::size_t kNode = 128;
        reserve(kNode + key.size() + memoryOfDefault(dictionary.element));
        it = dictionary.entries.emplace(key, Value::defaultOf(dictionary.element)).first;
    }
    return it->second;
}

void Machine::eraseEntry(const Value& key) {
    if (look(m_references.back()).as<Dictionary>().entries.contains(key.as<std::string>())) {
        change(m_references.back()).change<Dictionary>().entries.erase(key.as<std::string>());
    }
    removeReferences(1);
    m_call.lastError().number = 0;
}

void Machine::swapReferences() {
    auto& left = change(m_references[m_references.size() - 2]);
    std::swap(left, change(m_references.back()));
    removeReferences(2);
}

auto Machine::takeSource() -> const Value& {
    const auto& value = look(m_references.back());
    removeReferences(1);
    return value;
}

auto Machine::takeTarget() -> Value& {
    auto& value = change(m_references.back());
    removeReferences(1);
    return value;
}

void Machine::removeReferences(const std::size_t count) {
    if (count == 0) {
        return;
    }
    const auto size = m_references.size() - count;
    m_steps.resize(m_references[size].firstStep);
    m_keys.resize(m_references[size].firstKey);
    m_references.resize(size);
}

auto Machine::placeOf(const Array& array, const std::int64_t index) -> std::size_t {
    if (const auto place = array.find(index)) {
        return *place;
    }
    const auto text = "Index " + std::to_string(index);
    if (array.items.empty()) {
        fail(ErrorCode::IndexOutOfBounds, text + " in an empty array");
    }
    fail(ErrorCode::IndexOutOfBounds, text + " is outside of the bounds " + std::to_string(array.lower) + " To " + std::to_string(array.upper()));
}

// ---------------------------------------------------------------------------
// Loops
// ---------------------------------------------------------------------------

auto Machine::hasRound(const Value& counter, const std::size_t limit) -> bool {
    const auto test = [&]<typename T>(const T current) {
        return local(limit + 1).as<T>() >= 0 ? current <= local(limit).as<T>() : current >= local(limit).as<T>();
    };
    return counter.is<double>() ? test(counter.as<double>()) : test(counter.as<std::int64_t>());
}

void Machine::stepCounter(const std::size_t limit) {
    const auto before = pop();
    const auto& step = local(limit + 1);
    auto after = orFail(apply(BinaryOperator::Add, before, step));
    auto isNext = hasRound(after, limit);
    if (before.is<std::int64_t>() && (step.as<std::int64_t>() >= 0) != (after.as<std::int64_t>() >= before.as<std::int64_t>())) {
        isNext = false; // Went past the largest number, so past every limit.
    }
    push(isNext);
    push(std::move(after));
}

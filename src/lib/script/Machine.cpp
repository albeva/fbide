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

} // namespace

Machine::Machine(const Bytecode& bytecode, const RunOptions& options)
: m_bytecode(bytecode)
, m_call(startFolder(options.folder), options.print, options.cancelled) {}

auto Machine::run() -> RunResult {
    try {
        int exitCode = 0;
        auto failure = failureOf([&] {
            enter(m_bytecode.procedures.front());
            exitCode = execute();
        });
        while (failure && handle(*failure)) {
            failure = failureOf([&] { exitCode = execute(); });
        }
        if (!failure) {
            failure = failureOf([&] {
                if (auto status = m_call.finish(); status.isFailure) {
                    fail(ErrorCode::IgnoredFailure, std::move(status.message));
                }
                checkCancelled();
            });
        }
        return failure ? failed(*std::move(failure)) : RunResult { .exitCode = exitCode };
    } catch (const Cancelled&) {
        return { .exitCode = EXIT_FAILURE, .isCancelled = true };
    }
}

void Machine::fail(const ErrorCode code, std::string message) {
    throw Failure { .code = code, .message = std::move(message), .number = numberOf(code) };
}

template<typename Action>
auto Machine::failureOf(const Action& action) -> std::optional<Failure> {
    const auto make = [](const ErrorCode code, std::string message) { return Failure { .code = code, .message = std::move(message), .number = numberOf(code) }; };
    try {
        action();
        return std::nullopt;
    } catch (Failure& failure) {
        return std::move(failure);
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
    checkCancelled(); // The handler can fail again and again.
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
    for (const auto& frame : m_frames | std::views::reverse) {
        error.calls.push_back({ .procedure = frame.procedure->name, .position = frame.position() });
    }
    if (!error.calls.empty()) {
        error.position = error.calls.front().position;
    }
    return { .exitCode = EXIT_FAILURE, .error = std::move(error) };
}

void Machine::checkCancelled() const {
    if (m_call.isCancelled()) {
        throw Cancelled {};
    }
}

// ---------------------------------------------------------------------------
// Execution
// ---------------------------------------------------------------------------

auto Machine::execute() -> int {
    while (true) {
        auto& frame = m_frames.back();
        const auto& instruction = frame.procedure->instructions[frame.next++];
        const std::size_t a = instruction.a;

        switch (instruction.opcode) {
        case Opcode::PushConstant:
            pushCopy(m_bytecode.constants[a]);
            break;
        case Opcode::PushDefault:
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
            addStep({ .isField = false, .index = popInteger() });
            break;
        case Opcode::ReferField:
            addStep({ .isField = true, .index = static_cast<std::int64_t>(a) });
            break;
        case Opcode::CheckReference:
            std::ignore = look(m_references.back());
            break;
        case Opcode::PeekReference:
            pushCopy(look(m_references.back()));
            break;
        case Opcode::LoadReference:
            pushCopy(takeSource());
            break;
        case Opcode::StoreReference:
            store(takeTarget());
            break;
        case Opcode::AppendReference: {
            const auto text = pop();
            takeTarget().change<std::string>() += text.as<std::string>();
            break;
        }
        case Opcode::ReDimReference: {
            const auto upper = popInteger();
            const auto lower = popInteger();
            auto& array = takeTarget();
            if (a == 0) {
                array = Value::defaultOf(array.type()); // Rather than copying a shared one, to drop its elements.
            }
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
        case Opcode::BoundOfReference: {
            const auto& array = takeSource().as<Array>();
            push(a != 0 ? array.upper() : array.lower);
            break;
        }

        case Opcode::MakeArray: {
            const auto upper = popInteger();
            const auto lower = popInteger();
            Array array { .element = m_bytecode.types[a], .lower = 0, .items = {} };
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

void Machine::callHost(const HostFunction& function, const bool ignoresResult) {
    const auto& parameters = function.signature.parameters;
    const auto first = m_values.size() - parameters.size();
    const auto arguments = std::span { m_values }.subspan(first);
    auto result = function.invoke(m_call, arguments);
    checkCancelled();
    if (function.setsErr) {
        m_call.lastError().number = result.number;
    }
    if (result.kind != HostResult::Kind::Success && result.message.empty()) {
        result.message = function.name + " failed with the status " + std::to_string(result.number);
    }
    if (result.kind == HostResult::Kind::Error || result.kind == HostResult::Kind::Stop) {
        throw Failure { .code = ErrorCode::HostError, .message = std::move(result.message), .number = result.number, .isFinal = result.kind == HostResult::Kind::Stop };
    }

    const auto count = static_cast<std::size_t>(std::ranges::count_if(parameters, &Parameter::isByRef));
    auto reference = m_references.size() - count;
    for (std::size_t index = 0; index < parameters.size(); index++) {
        if (parameters[index].isByRef) {
            change(m_references[reference]) = std::move(arguments[index]);
            reference++;
        }
    }
    removeReferences(count);
    m_values.resize(first);

    if (!ignoresResult) {
        push(std::move(result.value));
        if (result.kind == HostResult::Kind::Failure) {
            m_call.lastError().message = std::move(result.message);
        }
    } else if (result.kind == HostResult::Kind::Failure) {
        throw Failure { .code = ErrorCode::IgnoredFailure, .message = std::move(result.message), .number = result.number };
    }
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
    m_references.push_back({ .slot = slot, .firstStep = m_steps.size(), .stepCount = 0 });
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
        if (step.isField) {
            value = &value->as<Record>().fields[static_cast<std::size_t>(step.index)];
        } else {
            const auto& array = value->as<Array>();
            value = &array.items[placeOf(array, step.index)];
        }
    }
    return *value;
}

auto Machine::change(const Reference& reference) -> Value& {
    auto* value = &m_values[reference.slot];
    for (const auto& step : stepsOf(reference)) {
        if (step.isField) {
            value = &value->change<Record>().fields[static_cast<std::size_t>(step.index)];
        } else {
            const auto place = placeOf(value->as<Array>(), step.index);
            value = &value->change<Array>().items[place];
        }
    }
    return *value;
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

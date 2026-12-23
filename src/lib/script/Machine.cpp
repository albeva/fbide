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

} // namespace

Machine::Machine(const Bytecode& bytecode, const RunOptions& options)
: m_bytecode(bytecode)
, m_call(std::filesystem::absolute(options.folder.empty() ? "." : options.folder).lexically_normal(), options.print, options.cancelled) {}

auto Machine::run() -> RunResult {
    try {
        enter(m_bytecode.procedures.front());
        const auto exitCode = execute();
        if (auto status = m_call.finish(); status.isFailure) {
            fail(ErrorCode::IgnoredFailure, std::move(status.message));
        }
        checkCancelled();
        return { .exitCode = exitCode };
    } catch (const Cancelled&) {
        return { .exitCode = EXIT_FAILURE, .isCancelled = true };
    } catch (Failure& failure) {
        return failed(failure.code, std::move(failure.message));
    } catch (const std::bad_alloc&) {
        return failed(ErrorCode::OutOfMemory, "Not enough memory");
    } catch (const std::exception& exception) {
        return failed(ErrorCode::HostError, exception.what());
    }
}

void Machine::fail(const ErrorCode code, std::string message) {
    throw Failure { .code = code, .message = std::move(message) };
}

template<typename T>
auto Machine::orFail(std::expected<T, ErrorCode>&& result) -> T {
    if (!result) {
        fail(result.error(), describe(result.error()));
    }
    return *std::move(result);
}

auto Machine::failed(const ErrorCode code, std::string message) const -> RunResult {
    RunError error { .diagnostic = { .code = code, .position = {}, .message = std::move(message) }, .calls = {} };
    for (const auto& frame : m_frames | std::views::reverse) {
        error.calls.push_back({ .procedure = frame.procedure->name, .position = frame.procedure->positions[std::max<std::size_t>(frame.next, 1) - 1] });
    }
    if (!error.calls.empty()) {
        error.diagnostic.position = error.calls.front().position;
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
            break;
        }
        case Opcode::EraseReference: {
            auto& array = takeTarget();
            array = Value::defaultOf(array.type());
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
        case Opcode::ItemOfValue: {
            const auto index = popInteger();
            const auto& array = m_values.back().as<Array>();
            Value item { array.items[placeOf(array, index)] };
            m_values.back() = std::move(item);
            break;
        }
        case Opcode::FieldOfValue: {
            Value field { m_values.back().as<Record>().fields[a] };
            m_values.back() = std::move(field);
            break;
        }
        case Opcode::BoundOfValue: {
            const auto& array = m_values.back().as<Array>();
            m_values.back() = a != 0 ? array.upper() : array.lower;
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
            m_call.print(pop().toPrintText());
            break;
        case Opcode::PrintColumn:
            m_call.print(spacesAt(m_call.column()));
            break;
        case Opcode::PrintLine:
            m_call.print("\n");
            break;
        case Opcode::WriteValue:
            m_call.print(pop().toWriteText());
            break;
        case Opcode::WriteComma:
            m_call.print(",");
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
    if (result.kind == HostResult::Kind::Error) {
        fail(ErrorCode::HostError, std::move(result.message));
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
    } else if (result.kind == HostResult::Kind::Failure) {
        fail(ErrorCode::IgnoredFailure, result.message.empty() ? function.name + " failed with the status " + result.value.toText() : std::move(result.message));
    }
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

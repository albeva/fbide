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

// Calls inside each other only use memory, but an endless recursion should end soon.
constexpr std::size_t kMaxCalls = 10'000;
/// Most variables of all active procedures, which are 16 MB.
constexpr std::size_t kMaxValues = 1'000'000;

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

/// Not enough memory for anything else, so this is short enough to need none itself.
constexpr auto kOutOfMemory = "Out of memory";

/// Bytes of the first value of a variable.
auto memoryOfDefault(const Type& type) -> std::size_t {
    return type.record == nullptr || type.isContainer() ? 0 : type.record->memory;
}

/// Below a procedure that the host calls. Its variables are the arguments by reference.
auto hostFrame(const std::size_t slots) -> CompiledProcedure {
    return { .name = {}, .instructions = { { .opcode = Opcode::Finish } }, .positions = { Position {} }, .slots = slots };
}

} // namespace

Machine::Machine(const Bytecode& bytecode, const RunOptions& options)
: m_bytecode(bytecode)
, m_timeLimit(options.timeLimit)
, m_call(startFolder(options.folder), options.print, options.cancelled, options.memoryLimit)
, m_memory(m_call.memory()) {
    m_memory.watch(m_values);
}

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
    m_hostValues = values;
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
    m_hostValues = 0;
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
    } catch (const std::bad_alloc&) {
        // There wasn't even enough for the message of another failure.
        return failed({ .code = ErrorCode::OutOfMemory, .message = kOutOfMemory, .number = numberOf(ErrorCode::OutOfMemory) });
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
    } catch (const OverMemoryLimit&) {
        constexpr std::size_t kMegabyte = 1024 * 1024;
        const auto limit = m_memory.limit();
        auto failure = make(ErrorCode::MemoryLimit, "The script used more than " + (limit < kMegabyte ? std::to_string(limit) + " bytes" : std::to_string(limit / kMegabyte) + " MB") + " of memory");
        failure.isFinal = true;
        return failure;
    } catch (const std::bad_alloc&) {
        return make(ErrorCode::OutOfMemory, kOutOfMemory);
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

auto Machine::failed(Failure failure) -> RunResult {
    // First, as there may be no memory for the rest.
    m_values.resize(m_hostValues);
    Diagnostic error { .code = failure.code, .position = {}, .message = std::move(failure.message) };
    for (const auto& frame : m_frames | std::views::drop(m_hostFrames) | std::views::reverse) {
        error.calls.push_back({ .procedure = frame.procedure->name, .position = frame.position() });
    }
    if (!error.calls.empty()) {
        error.position = error.calls.front().position;
    }
    return { .exitCode = EXIT_FAILURE, .error = std::move(error) };
}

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

// ---------------------------------------------------------------------------
// Execution
// ---------------------------------------------------------------------------

auto Machine::execute() -> std::optional<int> {
    // `enter` has made room for all values of the procedure, so these stay valid until the next one.
    Frame* frame = nullptr;
    const Instruction* code = nullptr;
    Value* locals = nullptr;
    const auto useFrame = [&] {
        frame = &m_frames.back();
        code = frame->procedure->instructions.data();
        locals = m_values.data() + frame->values;
    };
    const auto jump = [&](const std::size_t target) {
        if (target < frame->next) {
            checkCancelled(); // Each round of a loop gets here.
        }
        frame->next = target;
    };
    const auto jumpIf = [&](const bool condition, const std::size_t target) {
        if (condition) {
            jump(target);
        }
    };
    const auto start = [&](Value& variable, const bool isChange) {
        if (isChange) {
            m_target = { .value = &variable };
        } else {
            m_source = { .value = &variable };
        }
    };
    // Replace the last two values, which are both a `T`.
    const auto combine = [&]<typename T>(std::type_identity<T> /* type */, const auto& operation) {
        auto& left = top(1);
        const auto result = operation(left.as<T>(), top().as<T>());
        if constexpr (std::same_as<decltype(result), const T>) {
            left.change<T>() = result;
        } else {
            left = result;
        }
        m_values.pop_back();
    };
    const auto isTrue = [&]<typename T>(std::type_identity<T> /* type */, const std::size_t op) {
        const auto result = compare(static_cast<BinaryOperator>(op), top(1).as<T>(), top().as<T>());
        m_values.pop_back();
        m_values.pop_back();
        return result;
    };
    constexpr std::type_identity<std::int64_t> kInteger;
    constexpr std::type_identity<double> kDouble;

    useFrame();
    while (true) {
        assert(frame == &m_frames.back() && locals == m_values.data() + frame->values);
        const auto& instruction = code[frame->next++];
        const std::size_t a = instruction.a;
        const std::size_t b = instruction.b;

        switch (instruction.opcode) {
        case Opcode::PushConstant:
            pushCopy(m_bytecode.constants[a]);
            break;
        case Opcode::PushInteger:
            push(std::int64_t { std::bit_cast<std::int32_t>(instruction.a) });
            break;
        case Opcode::PushDefault:
            m_memory.reserve(memoryOfDefault(m_bytecode.types[a]));
            push(Value::defaultOf(m_bytecode.types[a]));
            break;
        case Opcode::Pop:
            m_values.pop_back();
            break;
        case Opcode::Swap:
            std::swap(top(), top(1));
            break;

        case Opcode::LoadLocal:
            pushCopy(locals[a]);
            break;
        case Opcode::StoreLocal:
            locals[a] = std::move(top());
            m_values.pop_back();
            break;
        case Opcode::LoadShared:
            pushCopy(m_values[a]);
            break;
        case Opcode::StoreShared:
            m_values[a] = std::move(top());
            m_values.pop_back();
            break;
        case Opcode::LoadElement: {
            const auto& array = (b == 0 ? locals[a] : m_values[a]).as<Array>();
            top() = array.get(placeOf(array, top().as<std::int64_t>()));
            break;
        }
        case Opcode::StoreElement: {
            auto& array = b == 0 ? locals[a] : m_values[a];
            const auto place = placeOf(array.as<Array>(), pop<std::int64_t>());
            m_memory.reserveCopy(array);
            array.change<Array>().set(place, std::move(top()));
            m_values.pop_back();
            break;
        }

        case Opcode::PlaceLocal:
            start(locals[a], b != 0);
            break;
        case Opcode::PlaceShared:
            start(m_values[a], b != 0);
            break;
        case Opcode::PlaceParameter:
            if (const auto& reference = m_references[frame->references + a]; b == 0) {
                m_source = look(reference);
            } else {
                m_target = change(reference);
            }
            break;
        case Opcode::PlaceElement:
            if (const auto index = top(a).as<std::int64_t>(); b == 0) {
                m_source = elementOf(*m_source.value, index);
            } else {
                m_target = changeElement(*m_target.value, index);
            }
            break;
        case Opcode::PlaceEntry:
            if (const auto& key = top(a).as<std::string>(); b == 0) {
                m_source = { .value = &entryOf(*m_source.value, key) };
            } else {
                m_target = { .value = &changeEntry(*m_target.value, key) };
            }
            break;
        case Opcode::PlaceField:
            if (b == 0) {
                m_source = { .value = &m_source.value->as<Record>().fields[a] };
            } else {
                m_target = { .value = &changeField(*m_target.value, a) };
            }
            break;
        case Opcode::PeekPlace:
            push(read(m_target));
            break;
        case Opcode::LoadPlace:
            if (a == 0 && m_source.value != nullptr) {
                pushCopy(*m_source.value);
            } else {
                auto value = read(m_source);
                drop(a);
                push(std::move(value));
            }
            break;
        case Opcode::StorePlace:
            write(m_target, std::move(top(a)));
            drop(a + 1);
            break;
        case Opcode::UpdatePlace:
            write(m_target, std::move(top()));
            drop(a + 1);
            break;
        case Opcode::AppendPlace: {
            const auto& text = top().as<std::string>();
            m_memory.reserveText(*m_target.value, text.size());
            m_target.value->change<std::string>() += text;
            drop(a + 1);
            break;
        }
        case Opcode::BoundOfPlace: {
            const auto& array = m_source.value->as<Array>();
            const auto bound = b == 0 ? array.lower() : array.upper();
            drop(a);
            push(bound);
            break;
        }

        case Opcode::ReferLocal:
            refer(frame->values + a);
            break;
        case Opcode::ReferShared:
            refer(a);
            break;
        case Opcode::ReferParameter:
            referParameter(a);
            break;
        case Opcode::ReferElement:
            addStep({ .kind = StepKind::Element, .index = pop<std::int64_t>() });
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
            push(read(look(m_references.back())));
            break;
        case Opcode::ReDimReference: {
            const auto upper = pop<std::int64_t>();
            const auto lower = pop<std::int64_t>();
            auto& array = takeArray();
            if (a == 0) {
                array = Value::defaultOf(array.type()); // Rather than copying a shared one, to drop its elements.
            }
            m_memory.reserveCopy(array);
            m_memory.reserveArray(array.as<Array>(), lower, upper);
            if (const auto result = array.change<Array>().resize(lower, upper, true); !result) {
                fail(ErrorCode::InvalidBounds, result.error());
            }
            m_call.lastError().number = 0;
            break;
        }
        case Opcode::EraseReference: {
            auto& array = takeArray();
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

        case Opcode::MakeArray: {
            const auto upper = pop<std::int64_t>();
            const auto lower = pop<std::int64_t>();
            Array array { m_bytecode.types[a] };
            m_memory.reserveArray(array, lower, upper);
            if (const auto result = array.resize(lower, upper, false); !result) {
                fail(ErrorCode::InvalidBounds, result.error());
            }
            if (b > array.size()) {
                fail(ErrorCode::InvalidBounds, "The list has more values than the array");
            }
            push(std::move(array));
            break;
        }
        case Opcode::SetItem: {
            auto value = pop();
            top().change<Array>().set(a, std::move(value));
            break;
        }

        case Opcode::Unary:
            top() = apply(static_cast<UnaryOperator>(a), top());
            break;
        case Opcode::Binary: {
            const auto op = static_cast<BinaryOperator>(a);
            auto& left = top(1);
            if (left.is<std::string>() && !isComparison(op)) {
                m_memory.reserveText(left, top().as<std::string>().size());
                left.change<std::string>() += top().as<std::string>(); // In place, so that `a & b & c` makes one text.
            } else {
                left = orFail(apply(op, left, top()));
            }
            m_values.pop_back();
            break;
        }
        case Opcode::Convert:
            top() = orFail(convert(top(), static_cast<BaseType>(a)));
            break;
        case Opcode::AddInteger:
            combine(kInteger, [](const std::int64_t left, const std::int64_t right) { return wrapping(left, right, std::plus {}); });
            break;
        case Opcode::SubtractInteger:
            combine(kInteger, [](const std::int64_t left, const std::int64_t right) { return wrapping(left, right, std::minus {}); });
            break;
        case Opcode::MultiplyInteger:
            combine(kInteger, [](const std::int64_t left, const std::int64_t right) { return wrapping(left, right, std::multiplies {}); });
            break;
        case Opcode::BinaryInteger:
            combine(kInteger, [&](const std::int64_t left, const std::int64_t right) { return orFail(calculate(static_cast<BinaryOperator>(a), left, right)); });
            break;
        case Opcode::BinaryDouble:
            combine(kDouble, [&](const double left, const double right) { return calculate(static_cast<BinaryOperator>(a), left, right); });
            break;
        case Opcode::CompareInteger:
            combine(kInteger, [&](const std::int64_t left, const std::int64_t right) { return truth(compare(static_cast<BinaryOperator>(a), left, right)); });
            break;
        case Opcode::CompareDouble:
            combine(kDouble, [&](const double left, const double right) { return truth(compare(static_cast<BinaryOperator>(a), left, right)); });
            break;
        case Opcode::IntegerToBoolean:
            top() = top().as<std::int64_t>() != 0;
            break;
        case Opcode::IntegerToDouble:
            top() = static_cast<double>(top().as<std::int64_t>());
            break;

        case Opcode::Jump:
            jump(a);
            break;
        case Opcode::JumpIfTrue:
            jumpIf(pop<bool>(), a);
            break;
        case Opcode::JumpIfFalse:
            jumpIf(!pop<bool>(), a);
            break;
        case Opcode::JumpIfInteger:
            jumpIf(isTrue(kInteger, b), a);
            break;
        case Opcode::JumpIfDouble:
            jumpIf(isTrue(kDouble, b), a);
            break;
        case Opcode::JumpUnlessDouble:
            jumpIf(!isTrue(kDouble, b), a);
            break;
        case Opcode::ForTest:
            top() = hasRound(top(), b);
            break;
        case Opcode::ForStep:
            stepCounter(b);
            break;
        case Opcode::ForNext: {
            const auto [counterSlot, limitSlot] = ForSlots::from(instruction.b);
            auto& counter = locals[counterSlot].change<std::int64_t>();
            const auto limit = locals[limitSlot].as<std::int64_t>();
            const auto step = locals[limitSlot + 1].as<std::int64_t>();
            const auto before = std::exchange(counter, wrapping(counter, step, std::plus {}));
            // Past the largest number is past every limit.
            jumpIf(step >= 0 ? counter >= before && counter <= limit : counter < before && counter >= limit, a);
            break;
        }
        case Opcode::Call:
            enter(m_bytecode.procedures[a]);
            useFrame();
            break;
        case Opcode::Return:
            leave();
            useFrame();
            break;
        case Opcode::Finish:
            assert(m_frames.size() > 1 || isStatementEnd());
            return std::nullopt;
        case Opcode::End: {
            const auto exitCode = pop<std::int64_t>();
            assert(m_frames.size() > 1 || isStatementEnd());
            return exitCodeOf(exitCode);
        }
        case Opcode::SetHandler:
            setHandler(Handler { .frame = m_frames.size() - 1, .target = a }, b != 0);
            break;
        case Opcode::ClearHandler:
            setHandler(std::nullopt, b != 0);
            break;

        case Opcode::CallHost:
            callHost(*m_bytecode.functions[a], b != 0);
            break;
        case Opcode::LoadHost:
            push(m_bytecode.variables[a]->get());
            m_memory.noteAfter({}, top());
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
    const auto values = m_values.size() - procedure.values;
    const auto needed = values + procedure.slots + procedure.depth;
    if (m_frames.size() > kMaxCalls || (needed > kMaxValues && m_frames.size() > 1)) {
        fail(ErrorCode::TooManyCalls, "Too many nested calls");
    }
    if (needed > m_values.capacity()) {
        const auto capacity = std::max(needed, m_values.capacity() * 2);
        m_memory.reserve(capacity * sizeof(Value));
        m_values.reserve(capacity);
    }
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
    const auto giveBack = [&] { write(change(m_references.back()), arguments[static_cast<std::size_t>(index)]); };
    if (auto* variable = change(m_references.back()).value; variable != nullptr) {
        *variable = {};
    }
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
    m_memory.noteBefore(arguments);
    auto result = count == 1 ? invokeOnVariable(function, arguments) : function.invoke(m_call, arguments);
    if (count > 1) {
        auto reference = m_references.size() - count;
        for (std::size_t index = 0; index < parameters.size(); index++) {
            if (parameters[index].isByRef) {
                write(change(m_references[reference]), arguments[index]);
                reference++;
            }
        }
    }
    checkCancelled(true);
    m_memory.noteAfter(arguments, result.value);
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
// Places
// ---------------------------------------------------------------------------

void Machine::write(const Target& place, Value value) {
    if (place.value != nullptr) {
        *place.value = std::move(value);
    } else {
        place.array->set(place.item, std::move(value));
    }
}

auto Machine::elementOf(const Value& array, const std::int64_t index) -> Source {
    const auto& items = array.as<Array>();
    const auto place = placeOf(items, index);
    return { .value = items.valueAt(place), .array = &items, .item = place };
}

auto Machine::entryOf(const Value& dictionary, const std::string& key) -> const Value& {
    const auto& entries = dictionary.as<Dictionary>().entries;
    const auto it = entries.find(key);
    if (it == entries.end()) {
        fail(ErrorCode::IndexOutOfBounds, "The dictionary has no " + quote(key));
    }
    return it->second;
}

auto Machine::changeElement(Value& array, const std::int64_t index) -> Target {
    const auto place = placeOf(array.as<Array>(), index);
    m_memory.reserveCopy(array);
    auto& items = array.change<Array>();
    return { .value = items.valueAt(place), .array = &items, .item = place };
}

auto Machine::changeEntry(Value& dictionary, const std::string& key) -> Value& {
    m_memory.reserveCopy(dictionary);
    auto& [element, entries] = dictionary.change<Dictionary>();
    auto it = entries.find(key);
    if (it == entries.end()) {
        m_memory.reserve(kEntryMemory + key.size() + memoryOfDefault(element));
        it = entries.emplace(key, Value::defaultOf(element)).first;
    }
    return it->second;
}

auto Machine::changeField(Value& record, const std::size_t field) -> Value& {
    m_memory.reserveCopy(record);
    return record.change<Record>().fields[field];
}

auto Machine::placeOf(const Array& array, const std::int64_t index) -> std::size_t {
    if (const auto place = array.find(index)) {
        return *place;
    }
    const auto text = "Index " + std::to_string(index);
    if (array.size() == 0) {
        fail(ErrorCode::IndexOutOfBounds, text + " in an empty array");
    }
    fail(ErrorCode::IndexOutOfBounds, text + " is outside of the bounds " + std::to_string(array.lower()) + " To " + std::to_string(array.upper()));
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

auto Machine::look(const Reference& reference) const -> Source {
    Source place { .value = &m_values[reference.slot] };
    for (const auto& step : stepsOf(reference)) {
        switch (step.kind) {
        case StepKind::Field:
            place = { .value = &place.value->as<Record>().fields[static_cast<std::size_t>(step.index)] };
            break;
        case StepKind::Element:
            place = elementOf(*place.value, step.index);
            break;
        case StepKind::Entry:
            place = { .value = &entryOf(*place.value, m_keys[static_cast<std::size_t>(step.index)].as<std::string>()) };
            break;
        }
    }
    return place;
}

auto Machine::change(const Reference& reference) -> Target {
    Target place { .value = &m_values[reference.slot] };
    for (const auto& step : stepsOf(reference)) {
        switch (step.kind) {
        case StepKind::Field:
            place = { .value = &changeField(*place.value, static_cast<std::size_t>(step.index)) };
            break;
        case StepKind::Element:
            place = changeElement(*place.value, step.index);
            break;
        case StepKind::Entry:
            place = { .value = &changeEntry(*place.value, m_keys[static_cast<std::size_t>(step.index)].as<std::string>()) };
            break;
        }
    }
    return place;
}

auto Machine::takeArray() -> Value& {
    auto& array = *change(m_references.back()).value;
    removeReferences(1);
    return array;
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

void Machine::eraseEntry(const Value& key) {
    const auto& name = key.as<std::string>();
    if (look(m_references.back()).value->as<Dictionary>().entries.contains(name)) {
        auto& dictionary = *change(m_references.back()).value;
        m_memory.reserveCopy(dictionary);
        dictionary.change<Dictionary>().entries.erase(name);
    }
    removeReferences(1);
    m_call.lastError().number = 0;
}

void Machine::swapReferences() {
    const auto left = change(m_references[m_references.size() - 2]);
    const auto right = change(m_references.back());
    auto value = read(left);
    write(left, read(right));
    write(right, std::move(value));
    removeReferences(2);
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

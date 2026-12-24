//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "script/Bytecode.hpp"
#include "script/Instance.hpp"

namespace fbide::script {

/// Executes bytecode, first the main program, then calls from the host. Holds
/// all state in between. Calls of a script don't use the stack of the thread, so
/// it can run on any thread.
class Machine final {
public:
    NO_COPY_AND_MOVE(Machine)

    /// Both have to outlive this.
    Machine(const Bytecode& bytecode, const RunOptions& options);

    /// Execute the main program.
    [[nodiscard]] auto run() -> RunResult;
    /// Execute a procedure after the main program has ended. Changes those of
    /// `arguments` that are by reference. `result` is for a function.
    [[nodiscard]] auto call(const EntryPoint& entryPoint, std::span<Value> arguments, Value& result) -> RunResult;
    /// Finish what the library has open. Nothing can be executed after that.
    [[nodiscard]] auto finish() -> RunResult;
    /// Whether nothing can be executed any more: after `finish`, `End`, or an
    /// error in the main program.
    [[nodiscard]] auto isOver() const -> bool { return m_isOver; }

private:
    /// Thrown by `fail`, and caught by `attempt`.
    struct Failure {
        ErrorCode code;
        std::string message;
        std::int64_t number;  ///< For `Err`.
        bool isFinal = false; ///< Doesn't go to an error handler.
    };
    struct Cancelled {};

    /// Step from a value to a part of it.
    enum class StepKind : std::uint8_t {
        Field,
        Element,
        Entry,
    };
    struct Step {
        StepKind kind;
        std::int64_t index; ///< For an entry, the place of its key in `m_keys`.
    };
    /// A variable or a part of it. Not a pointer to the part, because that would
    /// be invalid after `ReDim`: the steps are followed again at each use.
    struct Reference {
        std::size_t slot; ///< In the stack of values.
        std::size_t firstStep;
        std::size_t stepCount;
        std::size_t firstKey; ///< Its keys and those of all later references start there.
    };
    /// A procedure that is running.
    struct Frame {
        const CompiledProcedure* procedure;
        std::size_t next;       ///< Instruction to execute next.
        std::size_t values;     ///< Where its slots start in the stack of values.
        std::size_t references; ///< Where its parameters by reference start.
        [[nodiscard]] auto position() const -> Position { return procedure->positions[std::max<std::size_t>(next, 1) - 1]; }
    };
    /// Where errors go: an instruction of an active procedure.
    struct Handler {
        std::size_t frame;
        std::size_t target;
    };
    /// What the end of a procedure that uses `On Error` gives back.
    struct SavedHandler {
        std::size_t frame;
        std::optional<Handler> before;                  ///< When the procedure started.
        std::optional<std::optional<Handler>> local {}; ///< Before the first `On Local Error`.
    };

    [[noreturn]] static void fail(ErrorCode code, std::string message);
    /// The value, or stop with the error.
    template<typename T>
    [[nodiscard]] static auto orFail(std::expected<T, ErrorCode>&& result) -> T;
    /// Do something, and give the failure that ended it.
    template<typename Action>
    [[nodiscard]] auto failureOf(const Action& action) const -> std::optional<Failure>;
    /// Do something that executes code, with the error handlers of the script.
    /// `Action` gives an exit code when the script has ended.
    template<typename Action>
    [[nodiscard]] auto attempt(const Action& action) -> RunResult;
    /// Let the script continue in its error handler, if it has one.
    [[nodiscard]] auto handle(Failure& failure) -> bool;
    [[nodiscard]] auto failed(Failure failure) const -> RunResult;
    /// The main program or a call from the host starts now.
    void startClock();

    // Limits
    /// Stop when the host cancelled the script, or its time is over. Doesn't
    /// look at the clock each time unless `isExact` is set.
    void checkCancelled(bool isExact = false);
    /// Note that values will use more memory, and stop when it is too much.
    void reserve(const std::size_t bytes) {
        if (m_memoryLimit != 0 && (m_grown += bytes) > m_allowed) {
            checkMemory(bytes);
        }
    }
    /// The same for making a text in `value` longer.
    void reserveText(const Value& value, std::size_t added);
    /// The same for changing a value that others share.
    void reserveCopy(const Value& value) {
        if (m_memoryLimit != 0 && value.isShared()) {
            reserve(shallowMemoryOf(value));
        }
    }
    /// The same for changing the bounds of an array.
    void reserveArray(const Array& array, std::int64_t lower, std::int64_t upper);
    /// Note that values already use more memory, and stop when it is too much.
    void noteGrowth(const std::size_t bytes) {
        if ((m_grown += bytes) > m_allowed) {
            checkMemory(0);
        }
    }
    /// Count the memory of all values, and stop when `bytes` more are too much.
    void checkMemory(std::size_t bytes);
    [[nodiscard]] auto tooMuchMemory() const -> Failure;
    /// What `growthSince` compares.
    struct Content {
        const void* place;
        std::size_t bytes;
    };
    [[nodiscard]] static auto contentsOf(std::span<const Value> values) -> std::vector<Content>;
    /// Bytes that values have more than before a function of the host.
    [[nodiscard]] static auto growthSince(const std::vector<Content>& before, std::span<const Value> values) -> std::size_t;

    /// Execute until the main program or the call from the host ends. Gives an
    /// exit code when the script ends with `End`.
    [[nodiscard]] auto execute() -> std::optional<int>;
    void enter(const CompiledProcedure& procedure);
    void leave();
    /// Whether the stacks have only variables, as between two statements.
    [[nodiscard]] auto isStatementEnd() const -> bool;
    /// Call a function with one argument by reference. The variable is empty
    /// during the call, so the argument has its content alone, and the function
    /// can change it without a copy.
    [[nodiscard]] auto invokeOnVariable(const HostFunction& function, std::span<Value> arguments) -> HostResult;
    void callHost(const HostFunction& function, bool ignoresResult);
    void jump(std::size_t target);
    void setHandler(std::optional<Handler> handler, bool isLocal);
    /// Undo what the procedure that ends did with `setHandler`.
    void restoreHandler();
    /// `Print` and a few others set `Err`, as in FreeBASIC.
    void print(std::string_view text);
    [[nodiscard]] static auto exitCodeOf(std::int64_t code) -> int;

    // Values
    void push(Value value) { m_values.push_back(std::move(value)); }
    /// Push a copy. Integers are the most common, and quicker this way.
    void pushCopy(const Value& value) {
        if (value.is<std::int64_t>()) {
            push(value.as<std::int64_t>());
        } else {
            push(Value { value });
        }
    }
    [[nodiscard]] auto pop() -> Value;
    [[nodiscard]] auto popInteger() -> std::int64_t { return popSimple<std::int64_t>(); }
    [[nodiscard]] auto popBoolean() -> bool { return popSimple<bool>(); }
    template<typename T>
    [[nodiscard]] auto popSimple() -> T {
        const auto value = m_values.back().as<T>();
        m_values.pop_back();
        return value;
    }
    /// Move the last value to `target`, which is another one on the stack.
    void store(Value& target) {
        auto& value = m_values.back();
        if (value.is<std::int64_t>() && target.is<std::int64_t>()) {
            target.change<std::int64_t>() = value.as<std::int64_t>();
        } else {
            target = std::move(value);
        }
        m_values.pop_back();
    }
    [[nodiscard]] auto local(std::size_t slot) -> Value& { return m_values[m_frames.back().values + slot]; }

    // References
    void refer(std::size_t slot);
    /// Another reference to what a parameter refers to.
    void referParameter(std::size_t parameter);
    void addStep(Step step);
    /// The value that a reference stands for now, to look at.
    [[nodiscard]] auto look(const Reference& reference) const -> const Value&;
    /// The same to change it. Creates missing entries of dictionaries.
    [[nodiscard]] auto change(const Reference& reference) -> Value&;
    /// Entry of a dictionary, which has to be there.
    [[nodiscard]] static auto entryOf(const Dictionary& dictionary, const std::string& key) -> const Value&;
    /// Entry of a dictionary. Makes it when it is missing.
    [[nodiscard]] auto changeEntry(Dictionary& dictionary, const std::string& key) -> Value&;
    /// Remove the last reference, and look at its value.
    [[nodiscard]] auto takeSource() -> const Value&;
    /// Remove the last reference, and change its value.
    [[nodiscard]] auto takeTarget() -> Value&;
    void removeReferences(std::size_t count);
    /// Remove the last reference, and an entry of the dictionary that it stands for.
    void eraseEntry(const Value& key);
    /// Exchange the values of the last two references, and remove them.
    void swapReferences();
    [[nodiscard]] auto stepsOf(const Reference& reference) const -> std::span<const Step> { return std::span { m_steps }.subspan(reference.firstStep, reference.stepCount); }
    /// Place of an element in the items of an array.
    [[nodiscard]] static auto placeOf(const Array& array, std::int64_t index) -> std::size_t;

    // Loops
    [[nodiscard]] auto hasRound(const Value& counter, std::size_t limit) -> bool;
    void stepCounter(std::size_t limit);

    const Bytecode& m_bytecode;
    std::chrono::milliseconds m_timeLimit;
    std::size_t m_memoryLimit;
    std::size_t m_grown = 0;   ///< Bytes for new values since the last count.
    std::size_t m_allowed = 0; ///< When to count again.
    unsigned m_checks = 0;     ///< Since the last look at the clock.
    bool m_isOver = false;
    Call m_call;
    std::vector<Value> m_values;
    std::vector<Reference> m_references;
    std::vector<Step> m_steps; ///< Of the references, in their order.
    std::vector<Value> m_keys; ///< Of the steps to entries, in their order.
    std::vector<Frame> m_frames;
    std::size_t m_hostFrames = 0; ///< Those below a procedure that the host called.
    std::optional<Handler> m_handler;
    std::vector<SavedHandler> m_savedHandlers; ///< At most one for each frame, in their order.
};

} // namespace fbide::script

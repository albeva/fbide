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
    /// Where a value is now. An array can store it without a `Value`.
    template<typename V, typename A>
    struct Place {
        V* value = nullptr;
        A* array = nullptr; ///< Has the value when `value` is nullptr.
        std::size_t item = 0;
    };
    using Source = Place<const Value, const Array>;
    using Target = Place<Value, Array>;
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
    [[nodiscard]] auto failureOf(const Action& action) -> std::optional<Failure>;
    /// Do something that executes code, with the error handlers of the script.
    /// `Action` gives an exit code when the script has ended.
    template<typename Action>
    [[nodiscard]] auto attempt(const Action& action) -> RunResult;
    /// Let the script continue in its error handler, if it has one.
    [[nodiscard]] auto handle(Failure& failure) -> bool;
    /// The end after a failure. Drops the variables of the code that has failed.
    [[nodiscard]] auto failed(Failure failure) -> RunResult;
    /// The main program or a call from the host starts now.
    void startClock();

    /// Stop when the host cancelled the script, or its time is over. Doesn't
    /// look at the clock each time unless `isExact` is set.
    void checkCancelled(bool isExact = false);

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
    void setHandler(std::optional<Handler> handler, bool isLocal);
    /// Undo what the procedure that ends did with `setHandler`.
    void restoreHandler();
    /// `Print` and a few others set `Err`, as in FreeBASIC.
    void print(std::string_view text);
    [[nodiscard]] static auto exitCodeOf(std::int64_t code) -> int;

    // Values
    void push(Value value) { m_values.push_back(std::move(value)); }
    /// Push a copy. An Integer is the most common, and quicker this way.
    void pushCopy(const Value& value) {
        if (value.is<std::int64_t>()) {
            push(value.as<std::int64_t>());
        } else {
            push(Value { value });
        }
    }
    [[nodiscard]] auto pop() -> Value;
    template<typename T>
    [[nodiscard]] auto pop() -> T {
        const auto value = m_values.back().as<T>();
        m_values.pop_back();
        return value;
    }
    /// The last value, or the one so many below it.
    [[nodiscard]] auto top(const std::size_t below = 0) -> Value& { return m_values[m_values.size() - 1 - below]; }
    /// Remove the last values. There are only a few.
    void drop(std::size_t count) {
        for (; count > 0; count--) {
            m_values.pop_back();
        }
    }
    [[nodiscard]] auto local(const std::size_t slot) -> Value& { return m_values[m_frames.back().values + slot]; }

    // Places
    [[nodiscard]] static auto read(const auto& place) -> Value { return place.value != nullptr ? *place.value : place.array->get(place.item); }
    static void write(const Target& place, Value value);
    /// Part of a value, to look at. Stops the script when it isn't there.
    [[nodiscard]] static auto elementOf(const Value& array, std::int64_t index) -> Source;
    [[nodiscard]] static auto entryOf(const Value& dictionary, const std::string& key) -> const Value&;
    /// The same to change it. Creates a missing entry.
    [[nodiscard]] auto changeElement(Value& array, std::int64_t index) -> Target;
    [[nodiscard]] auto changeEntry(Value& dictionary, const std::string& key) -> Value&;
    [[nodiscard]] auto changeField(Value& record, std::size_t field) -> Value&;
    /// Place of an element in the items of an array.
    [[nodiscard]] static auto placeOf(const Array& array, std::int64_t index) -> std::size_t;

    // References
    void refer(std::size_t slot);
    /// Another reference to what a parameter refers to.
    void referParameter(std::size_t parameter);
    void addStep(Step step);
    /// Where the value is that a reference stands for, to look at it.
    [[nodiscard]] auto look(const Reference& reference) const -> Source;
    /// The same to change it. Creates missing entries of dictionaries.
    [[nodiscard]] auto change(const Reference& reference) -> Target;
    /// Remove the last reference, and change the array that it stands for.
    [[nodiscard]] auto takeArray() -> Value&;
    void removeReferences(std::size_t count);
    /// Remove the last reference, and an entry of the dictionary that it stands for.
    void eraseEntry(const Value& key);
    /// Exchange the values of the last two references, and remove them.
    void swapReferences();
    [[nodiscard]] auto stepsOf(const Reference& reference) const -> std::span<const Step> { return std::span { m_steps }.subspan(reference.firstStep, reference.stepCount); }

    // Loops
    [[nodiscard]] auto hasRound(const Value& counter, std::size_t limit) -> bool;
    void stepCounter(std::size_t limit);

    const Bytecode& m_bytecode;
    std::chrono::milliseconds m_timeLimit;
    unsigned m_checks = 0; ///< Since the last look at the clock.
    bool m_isOver = false;
    std::vector<Value> m_values;
    Call m_call;
    Memory& m_memory; ///< That of `m_call`.
    // The place that the last instructions went to. Valid only as long as nothing else is executed.
    Source m_source;
    Target m_target;
    std::vector<Reference> m_references;
    std::vector<Step> m_steps; ///< Of the references, in their order.
    std::vector<Value> m_keys; ///< Of the steps to entries, in their order.
    std::vector<Frame> m_frames;
    std::size_t m_hostFrames = 0; ///< Those below a procedure that the host called.
    std::size_t m_hostValues = 0; ///< The same for values.
    std::optional<Handler> m_handler;
    std::vector<SavedHandler> m_savedHandlers; ///< At most one for each frame, in their order.
};

} // namespace fbide::script

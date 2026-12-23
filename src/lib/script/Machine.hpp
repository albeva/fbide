//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "script/Bytecode.hpp"
#include "script/Script.hpp"

namespace fbide::script {

/// Executes bytecode. Holds all state of one run. Calls of a script don't use
/// the stack of the thread, so it can run on any thread.
class Machine final {
public:
    NO_COPY_AND_MOVE(Machine)

    /// Both have to outlive this.
    Machine(const Bytecode& bytecode, const RunOptions& options);

    [[nodiscard]] auto run() -> RunResult;

private:
    /// Thrown by `fail`, and caught by `run`.
    struct Failure {
        ErrorCode code;
        std::string message;
        std::int64_t number;  ///< For `Err`.
        bool isFinal = false; ///< Doesn't go to an error handler.
    };
    struct Cancelled {};

    /// Step from a value to a part of it.
    struct Step {
        bool isField;
        std::int64_t index;
    };
    /// A variable or a part of it. Not a pointer to the part, because that would
    /// be invalid after `ReDim`: the steps are followed again at each use.
    struct Reference {
        std::size_t slot; ///< In the stack of values.
        std::size_t firstStep;
        std::size_t stepCount;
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
    [[nodiscard]] static auto failureOf(const Action& action) -> std::optional<Failure>;
    /// Let the script continue in its error handler, if it has one.
    [[nodiscard]] auto handle(Failure& failure) -> bool;
    [[nodiscard]] auto failed(Failure failure) const -> RunResult;
    void checkCancelled() const;

    /// Execute until the script ends. Gives the exit code.
    [[nodiscard]] auto execute() -> int;
    void enter(const CompiledProcedure& procedure);
    void leave();
    /// Whether the stacks have only variables, as between two statements.
    [[nodiscard]] auto isStatementEnd() const -> bool;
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
    /// The same to change it.
    [[nodiscard]] auto change(const Reference& reference) -> Value&;
    /// Remove the last reference, and look at its value.
    [[nodiscard]] auto takeSource() -> const Value&;
    /// Remove the last reference, and change its value.
    [[nodiscard]] auto takeTarget() -> Value&;
    void removeReferences(std::size_t count);
    [[nodiscard]] auto stepsOf(const Reference& reference) const -> std::span<const Step> { return std::span { m_steps }.subspan(reference.firstStep, reference.stepCount); }
    /// Place of an element in the items of an array.
    [[nodiscard]] static auto placeOf(const Array& array, std::int64_t index) -> std::size_t;

    // Loops
    [[nodiscard]] auto hasRound(const Value& counter, std::size_t limit) -> bool;
    void stepCounter(std::size_t limit);

    const Bytecode& m_bytecode;
    Call m_call;
    std::vector<Value> m_values;
    std::vector<Reference> m_references;
    std::vector<Step> m_steps; ///< Of the references, in their order.
    std::vector<Frame> m_frames;
    std::optional<Handler> m_handler;
    std::vector<SavedHandler> m_savedHandlers; ///< At most one for each frame, in their order.
};

} // namespace fbide::script

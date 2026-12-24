//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include <chrono>
#include <expected>
#include <typeindex>
#include "script/HostValues.hpp"
#include "script/Memory.hpp"
#include "script/Signature.hpp"

/**
 * How C++ functions become functions of a script. `Environment` uses this; a
 * host needs only `Call`, `Status` and `Raised`.
 */
namespace fbide::script {

/// Result of a function that a script can check. In the script it is an
/// `Integer`. When the script ignores a failure, it stops.
struct Status {
    std::int64_t code = 0;
    std::string message = {};   ///< Reason of a failure.
    bool isFailure = code != 0; ///< False for a number such as an exit code.
};

/// An error that stops the script, or goes to its error handler. A function
/// that needs only the message can use `std::string` instead.
struct Raised {
    std::string message;
    std::int64_t number = 1; ///< For `Err`.
    bool isFinal = false;    ///< Stops the script in any case.
};

/// What `Err`, `Erl` and `ErrorMessage` give.
struct LastError {
    std::int64_t number = 0;
    std::int64_t line = 0; ///< Of the last error that went to a handler.
    std::string message = {};
};

class Call;

/// What a library keeps during a run, see `Call::state`.
class RunState {
public:
    NO_COPY_AND_MOVE(RunState)
    RunState() = default;
    virtual ~RunState() = default;
    /// Called when the script has ended without an error.
    [[nodiscard]] virtual auto finish(Call& /* call */) -> Status { return {}; }
};

/**
 * The running script, as a function of the host sees it. Such a function gets
 * it by taking a `Call&` or `const Call&` as its first parameter.
 */
class Call final {
public:
    NO_COPY_AND_MOVE(Call)
    using Print = std::function<void(std::string_view)>;
    using Clock = std::chrono::steady_clock;

    /// `folder` has to be absolute. A `memoryLimit` of 0 is none.
    Call(std::filesystem::path folder, Print print, const std::atomic<bool>* cancelled, std::size_t memoryLimit = 0);
    ~Call() = default;

    /// Current folder of the script. Not the one of the process.
    [[nodiscard]] auto folder() const -> const std::filesystem::path& { return m_folder; }
    void setFolder(std::filesystem::path folder) { m_folder = std::move(folder); }
    /// Absolute path for a path from the script, which is UTF-8 with `/`.
    [[nodiscard]] auto resolve(std::string_view path) const -> std::filesystem::path;

    /// Write to the output of the script.
    void print(std::string_view text);
    /// Number of bytes in the current line of the output.
    [[nodiscard]] auto column() const -> std::size_t { return m_column; }
    /// Functions that take long have to stop soon after this is true: when the
    /// host cancelled the script, or when its time is over.
    [[nodiscard]] auto isCancelled() const -> bool { return isCancelledByHost() || isLate(); }
    [[nodiscard]] auto isCancelledByHost() const -> bool { return m_cancelled != nullptr && m_cancelled->load(std::memory_order_relaxed); }
    [[nodiscard]] auto isLate() const -> bool { return m_end && Clock::now() >= *m_end; }
    /// When the script has to end.
    void setEnd(std::optional<Clock::time_point> end) { m_end = end; }
    /// Say how many bytes will be allocated, which stops the script when they
    /// are too many. For functions that make a large value from a small one,
    /// or from a file. The machine counts what all others give back.
    void reserve(const std::size_t bytes) const { m_memory.reserve(bytes); }
    /// Append to a text that can become large.
    void append(std::string& text, std::string_view added) const;
    [[nodiscard]] auto memory() const -> Memory& { return m_memory; }

    [[nodiscard]] auto lastError() -> LastError& { return m_lastError; }

    /// The only `T` of this run. Made when it is used for the first time.
    template<std::derived_from<RunState> T>
    [[nodiscard]] auto state() -> T& {
        auto& state = m_states[std::type_index { typeid(T) }];
        if (state == nullptr) {
            state = std::make_unique<T>();
        }
        return static_cast<T&>(*state);
    }
    /// Finish all states. Gives the first failure.
    [[nodiscard]] auto finish() -> Status;
    /// Remove all states, as at the end of a script that has failed.
    void dropStates() { m_states.clear(); }

private:
    std::filesystem::path m_folder;
    Print m_print;
    const std::atomic<bool>* m_cancelled;
    mutable Memory m_memory; ///< Counting changes nothing for anybody else.
    std::optional<Clock::time_point> m_end;
    std::size_t m_column = 0;
    LastError m_lastError;
    std::map<std::type_index, std::unique_ptr<RunState>> m_states;
};

/// What a call of a host function gave.
struct HostResult {
    enum class Kind : std::uint8_t {
        Success,
        Failure, ///< Stops the script when it ignores the result.
        Error,   ///< Stops the script, or goes to its error handler.
        Stop,    ///< Stops the script in any case.
    };
    Value value = {};
    std::string message = {}; ///< Reason, if it isn't a success.
    Kind kind = Kind::Success;
    std::int64_t number = 0; ///< For `Err`.
};

struct HostFunction {
    std::string name;
    Signature signature;
    /// Gets one value for each parameter, and can change those by reference.
    std::function<HostResult(Call&, std::span<Value>)> invoke;
    bool setsErr = false; ///< Changes `Err` also when it succeeds.
};

/// A procedure that a script can have for the host to call.
struct HostProcedure {
    std::string name;
    Signature signature;
};

struct HostVariable {
    std::string name;
    Type type;
    std::function<Value()> get;
    std::function<void(const Value&)> set; ///< Empty for a read-only variable.
};

/// Name of a parameter in C++ code, with an optional default value.
struct ParameterName {
    ParameterName(const char* parameterName) // NOLINT(*-explicit-constructor, *-explicit-conversions)
    : name(parameterName) {}
    ParameterName(const char* parameterName, Value value)
    : name(parameterName)
    , defaultValue(std::move(value)) {}

    std::string name;
    std::optional<Value> defaultValue;
};

namespace detail {
    /// How a result becomes one of a script.
    template<typename T>
    struct Result {
        static_assert(HostType<T>, "Not a type for a result");
        static auto type() -> Type { return typeOf<T>(); }
        static auto make(T result) -> HostResult { return { .value = toValue<T>(std::move(result)) }; }
    };
    template<>
    struct Result<void> {
        static auto type() -> Type { return { .base = BaseType::None }; }
    };
    template<>
    struct Result<Status> {
        static auto type() -> Type { return { .base = BaseType::Integer }; }
        static auto make(Status result) -> HostResult {
            return { .value = result.code, .message = std::move(result.message), .kind = result.isFailure ? HostResult::Kind::Failure : HostResult::Kind::Success, .number = result.code };
        }
    };
    template<typename T, typename E>
        requires std::same_as<E, std::string> || std::same_as<E, Raised>
    struct Result<std::expected<T, E>> {
        static auto type() -> Type { return Result<T>::type(); }
        static auto make(std::expected<T, E> result) -> HostResult {
            if (!result.has_value()) {
                Raised raised { std::move(result.error()) };
                return { .message = std::move(raised.message), .kind = raised.isFinal ? HostResult::Kind::Stop : HostResult::Kind::Error, .number = raised.number };
            }
            if constexpr (std::is_void_v<T>) {
                return {};
            } else {
                return Result<T>::make(*std::move(result));
            }
        }
    };

    template<typename T>
    inline constexpr bool isByRef = std::is_lvalue_reference_v<T> && !std::is_const_v<std::remove_reference_t<T>>;

    /// Where an argument is.
    struct Source {
        const Call& call;
        Value& value;
    };

    /// Holds an argument during a call, and writes it back when it is by reference.
    template<typename T>
    class Argument final {
    public:
        NO_COPY_AND_MOVE(Argument)
        explicit Argument(const Source& source)
        : m_source(source.value)
        , m_value(copyOf(source)) {}
        ~Argument() = default;

        /// The argument. Can be moved out when the function takes it by value.
        [[nodiscard]] auto get() -> T&& { return std::forward<T>(m_value); }
        void writeBack() {
            if constexpr (isByRef<T>) {
                auto value = toValue<std::remove_cvref_t<T>>(std::move(m_value));
                if (m_source.is<Array>()) {
                    value.template change<Array>().setLower(m_source.as<Array>().lower());
                }
                m_source = std::move(value);
            }
        }

    private:
        [[nodiscard]] static auto copyOf(const Source& source) -> std::remove_cvref_t<T> {
            if (source.value.content() != nullptr) {
                source.call.reserve(memoryOf(std::span { &source.value, 1 }));
            }
            return fromValue<std::remove_cvref_t<T>>(std::as_const(source.value));
        }

        Value& m_source;
        std::remove_cvref_t<T> m_value;
    };

    /// A text that the function only looks at stays where it is.
    template<>
    class Argument<const std::string&> final {
    public:
        NO_COPY_AND_MOVE(Argument)
        explicit Argument(const Source& source)
        : m_value(source.value.as<std::string>()) {}
        ~Argument() = default;

        [[nodiscard]] auto get() const -> const std::string& { return m_value; }
        void writeBack() const {}

    private:
        const std::string& m_value;
    };

    /// Values of any type are used as they are too, also to change them, and so
    /// is a text that the function changes.
    template<typename T>
        requires ScriptType<std::remove_cvref_t<T>> || std::same_as<T, std::string&>
    class Argument<T> final {
        using Content = std::remove_cvref_t<T>;

    public:
        NO_COPY_AND_MOVE(Argument)
        explicit Argument(const Source& source)
        : m_source(source.value) {}
        ~Argument() = default;

        [[nodiscard]] auto get() -> decltype(auto) {
            if constexpr (std::same_as<Content, Value>) {
                return std::as_const(m_source);
            } else if constexpr (IsArrayView<Content>::value) {
                return Content { m_source.as<Array>() };
            } else if constexpr (IsDictionaryView<Content>::value) {
                return Content { m_source.as<Dictionary>() };
            } else if constexpr (isByRef<T>) {
                return m_source.change<Content>();
            } else {
                return m_source.as<Content>();
            }
        }
        void writeBack() const {}

    private:
        Value& m_source;
    };

    template<typename T>
    class Argument<ArrayEdit<T>&> final {
    public:
        NO_COPY_AND_MOVE(Argument)
        explicit Argument(const Source& source)
        : m_value(source.value.template change<Array>()) {}
        ~Argument() = default;

        [[nodiscard]] auto get() -> ArrayEdit<T>& { return m_value; }
        void writeBack() const {}

    private:
        ArrayEdit<T> m_value;
    };

    /// The parameters of a procedure for scripts, without their names.
    template<typename... Parameters>
    [[nodiscard]] auto parametersOf() -> std::vector<Parameter> {
        std::vector<Parameter> list;
        (list.push_back({ .name = {}, .type = typeOf<std::remove_cvref_t<Parameters>>(), .isByRef = isByRef<Parameters> }), ...);
        return list;
    }

    /// Makes the script's view of a C++ signature.
    template<typename F>
    struct Binder;

    template<typename R, typename... Parameters>
    struct Binder<R(Parameters...)> {
        static auto signature() -> Signature { return { .parameters = parametersOf<Parameters...>(), .result = Result<R>::type() }; }

        template<typename F>
        static auto invoker(F function) {
            return [function = std::move(function)](Call& call, const std::span<Value> values) -> HostResult {
                return invoke(call, function, values, std::index_sequence_for<Parameters...> {});
            };
        }

        template<typename F, std::size_t... Index>
        static auto invoke([[maybe_unused]] const Call& call, const F& function, [[maybe_unused]] const std::span<Value> values, std::index_sequence<Index...> /* sequence */) -> HostResult {
            [[maybe_unused]] std::tuple<Argument<Parameters>...> arguments { Source { .call = call, .value = values[Index] }... };
            const auto writeBack = [&] { (std::get<Index>(arguments).writeBack(), ...); };
            if constexpr (std::is_void_v<R>) {
                function(std::get<Index>(arguments).get()...);
                writeBack();
                return {};
            } else {
                auto result = function(std::get<Index>(arguments).get()...);
                writeBack();
                return Result<R>::make(std::move(result));
            }
        }
    };

    /// The same with a leading `Call&`.
    template<typename R, typename... Parameters>
    struct Binder<R(Call&, Parameters...)> : Binder<R(Parameters...)> {
        template<typename F>
        static auto invoker(F function) {
            return [function = std::move(function)](Call& call, const std::span<Value> values) -> HostResult {
                const auto bound = [&](auto&&... arguments) -> R { return function(call, std::forward<decltype(arguments)>(arguments)...); };
                return Binder<R(Parameters...)>::invoke(call, bound, values, std::index_sequence_for<Parameters...> {});
            };
        }
    };

    template<typename R, typename... Parameters>
    struct Binder<R(const Call&, Parameters...)> : Binder<R(Call&, Parameters...)> {};

    template<typename T>
    struct SignatureOf;
    template<typename T>
    struct SignatureOf<std::function<T>> {
        using type = T;
    };

    /// `Binder` for a lambda or function.
    template<typename F>
    using BinderFor = Binder<typename SignatureOf<decltype(std::function { std::declval<F>() })>::type>;
} // namespace detail

} // namespace fbide::script

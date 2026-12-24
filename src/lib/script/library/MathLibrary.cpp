//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <cmath>
#include <random>
#include "script/Environment.hpp"
#include "script/Operators.hpp"
#include "script/library/CoreParts.hpp"
using namespace fbide::script;

namespace {

/// The default generator of FreeBASIC: a Mersenne Twister as `std::mt19937`,
/// but with another way from the seed to the first state.
class RandomNumbers final : public RunState {
public:
    NO_COPY_AND_MOVE(RandomNumbers)
    RandomNumbers() { setState(0); }
    ~RandomNumbers() override = default;

    /// Start over. Only the lowest 32 bits count.
    void setSeed(const double seed) {
        constexpr double kRange = 4294967296.0;
        const auto rest = std::fmod(std::trunc(seed), kRange);
        setState(std::isfinite(rest) ? static_cast<std::uint32_t>(static_cast<std::int64_t>(rest)) : 0);
    }

    /// Next number from 0 up to 1, which it never reaches.
    [[nodiscard]] auto next() -> double {
        constexpr double kRange = 4294967296.0;
        m_last = static_cast<double>(draw()) / kRange;
        return m_last;
    }
    /// The number that `next` gave before, or the first one.
    [[nodiscard]] auto last() const -> double { return m_last; }

private:
    static constexpr std::size_t kSize = 624;

    void setState(const std::uint32_t seed) {
        constexpr std::uint32_t kFactor = 1664525;
        constexpr std::uint32_t kSummand = 1013904223;
        m_state.front() = seed;
        for (std::size_t index = 1; index < kSize; index++) {
            m_state[index] = m_state[index - 1] * kFactor + kSummand;
        }
        m_index = kSize;
    }

    void twist() {
        constexpr std::size_t kDistance = 397;
        constexpr std::uint32_t kHighest = 0x80000000U;
        constexpr std::uint32_t kMatrix = 0x9908b0dfU;
        for (std::size_t index = 0; index < kSize; index++) {
            const auto mixed = (m_state[index] & kHighest) | (m_state[(index + 1) % kSize] & ~kHighest);
            m_state[index] = m_state[(index + kDistance) % kSize] ^ (mixed >> 1U) ^ ((mixed & 1U) * kMatrix);
        }
        m_index = 0;
    }

    [[nodiscard]] auto draw() -> std::uint32_t {
        if (m_index == kSize) {
            twist();
        }
        auto number = m_state[m_index++];
        number ^= number >> 11U;
        number ^= (number << 7U) & 0x9d2c5680U;
        number ^= (number << 15U) & 0xefc60000U;
        return number ^ (number >> 18U);
    }

    std::array<std::uint32_t, kSize> m_state {};
    std::size_t m_index = kSize;
    double m_last = 0;
};

auto random(Call& call, const double argument) -> double {
    auto& numbers = call.state<RandomNumbers>();
    return argument == 0 ? numbers.last() : numbers.next();
}

/// A seed of -1 is one that is different each time.
void randomize(Call& call, const double seed) {
    call.state<RandomNumbers>().setSeed(seed == -1 ? static_cast<double>(std::random_device {}()) : seed);
}

} // namespace

void fbide::script::addMaths(Environment& environment) {
    auto& env = environment;
    env.function("Abs", { "number" }, [](const std::int64_t number) { return number < 0 ? apply(UnaryOperator::Negate, number).as<std::int64_t>() : number; });
    env.function("Abs", { "number" }, [](const double number) { return std::abs(number); });
    env.function("Sgn", { "number" }, [](const std::int64_t number) { return static_cast<std::int64_t>(number > 0) - static_cast<std::int64_t>(number < 0); });
    env.function("Sgn", { "number" }, [](const double number) { return static_cast<double>(number > 0) - static_cast<double>(number < 0); });
    env.function("Int", { "number" }, [](const std::int64_t number) { return number; });
    env.function("Int", { "number" }, [](const double number) { return std::floor(number); });
    env.function("Fix", { "number" }, [](const std::int64_t number) { return number; });
    env.function("Fix", { "number" }, [](const double number) { return std::trunc(number); });
    env.function("Frac", { "number" }, [](const double number) { return number - std::trunc(number); });
    env.function("Min", { "a", "b" }, [](const std::int64_t one, const std::int64_t other) { return std::min(one, other); });
    env.function("Min", { "a", "b" }, [](const double one, const double other) { return std::min(one, other); });
    env.function("Max", { "a", "b" }, [](const std::int64_t one, const std::int64_t other) { return std::max(one, other); });
    env.function("Max", { "a", "b" }, [](const double one, const double other) { return std::max(one, other); });

    env.function("Sqr", { "number" }, [](const double number) { return std::sqrt(number); });
    env.function("Exp", { "number" }, [](const double number) { return std::exp(number); });
    env.function("Log", { "number" }, [](const double number) { return std::log(number); });
    env.function("Sin", { "angle" }, [](const double angle) { return std::sin(angle); });
    env.function("Cos", { "angle" }, [](const double angle) { return std::cos(angle); });
    env.function("Tan", { "angle" }, [](const double angle) { return std::tan(angle); });
    env.function("Asin", { "number" }, [](const double number) { return std::asin(number); });
    env.function("Acos", { "number" }, [](const double number) { return std::acos(number); });
    env.function("Atn", { "number" }, [](const double number) { return std::atan(number); });
    env.function("Atan2", { "y", "x" }, [](const double vertical, const double horizontal) { return std::atan2(vertical, horizontal); });

    env.function("Rnd", { { "number", 1.0 } }, &random);
    env.function("Randomize", { { "seed", -1.0 } }, &randomize);
}

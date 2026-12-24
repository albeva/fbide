//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"

namespace fbide::script {

/**
 * A value that its copies share until one of them changes.
 *
 * So a copy costs the same for a short text and for a large array. Copies can
 * be used on different threads, as if they had nothing in common.
 */
template<typename T>
class Shared final {
public:
    /// `T {}`, without using memory for it.
    Shared() = default;
    explicit Shared(T value)
    : m_box(std::make_unique<Box>(std::move(value)).release()) {}
    Shared(const Shared& other) noexcept
    : m_box(other.m_box) {
        if (m_box != nullptr) {
            m_box->owners.fetch_add(1, std::memory_order_relaxed);
        }
    }
    Shared(Shared&& other) noexcept
    : m_box(std::exchange(other.m_box, nullptr)) {}
    auto operator=(const Shared& other) noexcept -> Shared& { return *this = Shared { other }; }
    auto operator=(Shared&& other) noexcept -> Shared& {
        std::swap(m_box, other.m_box);
        return *this;
    }
    ~Shared() {
        if (m_box != nullptr && m_box->owners.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            const std::unique_ptr<Box> last { m_box };
        }
    }

    /// The value, to look at.
    [[nodiscard]] auto get() const -> const T& {
        static const T kDefault {};
        return m_box == nullptr ? kDefault : m_box->value;
    }
    /// The value, to change it. Makes a copy of its own first when it is shared.
    [[nodiscard]] auto change() -> T& {
        if (m_box == nullptr || m_box->owners.load(std::memory_order_acquire) != 1) {
            *this = Shared { get() };
        }
        return m_box->value;
    }

    /// Whether another copy has the same.
    [[nodiscard]] auto isShared() const -> bool { return m_box != nullptr && m_box->owners.load(std::memory_order_relaxed) != 1; }

private:
    struct Box {
        explicit Box(T content)
        : value(std::move(content)) {}
        T value;
        std::atomic<std::uint32_t> owners = 1;
    };
    Box* m_box = nullptr; ///< Owned by all copies together.
};

} // namespace fbide::script
